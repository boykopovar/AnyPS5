#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEJOURNAL_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINEJOURNAL_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/VertexInput.hpp"
#include "Recompiler.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

inline constexpr std::uint32_t PipelineJournalFileFormat = 23u;

// What a graphics pipeline is built from besides the device: the stage results (named by their
// run-stable identity), the vertex input layout, the descriptor set layout keys and the state
// fields the Pipeline constructor reads, with every other State field cleared
// (CanonicalPipelineState). The pipeline store keys on exactly this, and the journal records it so
// the next run builds the same VkPipeline before the title asks for it. A generated stage (the
// rect-list control and evaluation pair, the barycentric geometry stage) is built from the vertex
// and fragment results and the device's limits; its identity is in the key like any other stage's,
// so a replayed pipeline built from another device's generated module is missed, not used.
struct GraphicsPipelineRecipe {
    struct Stage {
        ShaderRecompiler::ShaderStage stage;
        ShaderRecompiler::PipelineIdentity identity;
        std::uint32_t pushConstantOffset;
        bool generated;
    };
    VkImageLayout attachmentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    std::vector<Stage> stages;
    VertexInputLayout vertexInput;
    std::vector<std::uint32_t> mainLayoutKey;
    std::vector<std::uint32_t> fragmentLayoutKey;
    bool splitSets = false;
    State state;
};

[[nodiscard]] State CanonicalPipelineState(const State& state);
[[nodiscard]] bool GeneratedPipelineStage(const State& state, std::span<const CompiledShader> shaders, ShaderRecompiler::ShaderStage stage);
[[nodiscard]] GraphicsPipelineRecipe MakeGraphicsPipelineRecipe(const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout);
[[nodiscard]] std::vector<std::byte> EncodeGraphicsPipelineRecipe(const GraphicsPipelineRecipe& recipe);
[[nodiscard]] bool DecodeGraphicsPipelineRecipe(std::span<const std::byte> bytes, GraphicsPipelineRecipe& recipe);

struct PipelineJournalCounters {
    bool loadedHeaderValid = false;
    std::uint64_t loadedRecipes = 0;
    std::uint64_t loadedModules = 0;
    std::uint64_t loadedBytes = 0;
    std::uint64_t droppedRecords = 0;
    double loadMs = 0;
    std::uint64_t replayedGraphics = 0;
    std::uint64_t replayedCompute = 0;
    std::uint64_t replayPresent = 0;
    std::uint64_t replaySkipped = 0;
    std::uint64_t replayMemoryRefused = 0;
    std::uint64_t replayRejected = 0;
    std::uint64_t replayFailed = 0;
    double replayMs = 0;
    std::uint32_t replayThreads = 0;
    std::uint64_t replayHeldPeakBytes = 0;
    std::uint64_t recordedGraphics = 0;
    std::uint64_t recordedCompute = 0;
    std::uint64_t recordedModules = 0;
    std::uint64_t writtenBytes = 0;
    std::uint64_t writeFailures = 0;
    std::uint64_t evictedRecords = 0;
    std::uint64_t evictedBytes = 0;
};

// A decimal switch of the pipeline store or journal, or its default when unset; anything else throws.
[[nodiscard]] std::uint64_t PipelineSwitch(const char* name, std::uint64_t fallback);
[[nodiscard]] bool PipelineJournalEnabled();
// True on a replay thread while it builds an entry: what it builds is already in the file.
[[nodiscard]] bool PipelineJournalReplaying();
[[nodiscard]] std::filesystem::path PipelineJournalPath();
[[nodiscard]] PipelineJournalCounters PipelineJournalTotals();

struct PipelineJournalReplayProgress {
    std::uint64_t done = 0;
    std::uint64_t total = 0;
    std::uint32_t running = 0;
};

[[nodiscard]] PipelineJournalReplayProgress PipelineJournalReplayed();
void RecordGraphicsPipeline(const GraphicsPipelineRecipe& recipe, std::span<const CompiledShader> shaders);
void RecordComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants);
using SetPipelineInputGeneration = std::function<void(std::uint64_t)>;
[[nodiscard]] bool RunOnPipelineJournalWriter(std::function<void(const SetPipelineInputGeneration&)> work, std::size_t bytes);
[[nodiscard]] bool BindPipelineJournal(std::uint64_t deviceFingerprint);
void FlushPipelineJournal();
void FlushPipelineJournalAtShutdown(std::chrono::milliseconds timeout = std::chrono::seconds(60));
struct JournalPipelineRecipes {
    std::uint64_t sourceVersion = 0;
    std::uint64_t device = 0;
    std::vector<std::pair<ShaderRecompiler::PipelineIdentity, bool>> keys;
    std::set<std::vector<std::byte>> graphics;
};

enum class JournalTail { Refuse, Cut };

[[nodiscard]] std::optional<JournalPipelineRecipes> ReadJournalPipelineRecipes(const std::filesystem::path& path, JournalTail tail = JournalTail::Refuse);

struct JournalComputePipeline {
    ShaderRecompiler::PipelineIdentity identity;
    bool pushConstants = false;
    std::uint64_t moduleOffset = 0;
    std::uint64_t modulePayloadBytes = 0;
    std::uint64_t modulePayloadHash = 0;
    std::uint32_t moduleBytes = 0;
    std::uint64_t device = 0;
};
[[nodiscard]] std::vector<JournalComputePipeline> ReadJournalComputePipelines(const std::filesystem::path& path);
[[nodiscard]] std::shared_ptr<const ShaderRecompiler::RecompileResult> ReadJournalComputeModule(const std::filesystem::path& path, const JournalComputePipeline& pipeline);
void ReportPipelineJournal() noexcept;

// Cancel stops the threads taking further entries (the pipeline each is building completes);
// Wait joins them. A device cancels its replay before it is replaced or destroyed.
class PipelineJournalReplay {
public:
    virtual ~PipelineJournalReplay() = default;
    virtual void Cancel() = 0;
    virtual void Wait() = 0;
    [[nodiscard]] virtual bool Done() const = 0;
    [[nodiscard]] virtual bool WaitedForJournalLock() const = 0;
};

enum class ComputePipelineReplayStatus { Built, Present, Building, Empty, MemoryRefused, Cancelled, Skipped };

struct PipelineJournalHooks {
    std::function<ComputePipelineReplayStatus(const ShaderRecompiler::RecompileResult& shader, bool pushConstants, std::stop_token stop)> compute;
    bool computeOnly = false;
};

class PipelineJournalUse {
public:
    enum class Mode { Shared, Exclusive };
    enum class Failure { Io, Contended };
    [[nodiscard]] static std::unique_ptr<PipelineJournalUse> TryAcquire(const std::filesystem::path& directory, Mode mode, Failure* failure = nullptr);
    ~PipelineJournalUse();
    PipelineJournalUse(const PipelineJournalUse&) = delete;
    PipelineJournalUse& operator=(const PipelineJournalUse&) = delete;

private:
    struct Lock;
    explicit PipelineJournalUse(std::unique_ptr<Lock> lock);
    std::unique_ptr<Lock> lock;
};

[[nodiscard]] std::filesystem::path PipelineJournalDirectory();
[[nodiscard]] std::filesystem::path PipelineJournalFile(const std::filesystem::path& directory);

using PipelineIdText = std::array<char, 40>;

[[nodiscard]] bool PipelineIdsTraced() noexcept;
[[nodiscard]] PipelineIdText ComputePipelineId(std::uint64_t high, std::uint64_t low, bool pushConstants) noexcept;
[[nodiscard]] PipelineIdText GraphicsPipelineId(const GraphicsPipelineRecipe& recipe) noexcept;
void TracePipelineId(const char* site, const char* id, const char* outcome, const char* detail = "") noexcept;

[[nodiscard]] std::uint64_t PipelineJournalDeviceFingerprint(const VkPhysicalDeviceProperties& properties);
[[nodiscard]] std::shared_ptr<PipelineJournalReplay> StartPipelineJournalReplay(const Context& context, std::uint64_t deviceFingerprint, PipelineJournalHooks hooks);

}

#endif
