#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_THINDRAW_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRAW_THINDRAW_HPP

#include "IntermediateRepresentation/IrMetadata/ResourcePlan.hpp"
#include "Optimization/SrtWalker.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/Recipe.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace AgcDriver::DriverDetail {

struct ThinStageWords {
    std::vector<ShaderRecompiler::DescriptorValue> descriptors;
    std::vector<std::uint32_t> flat;
    std::vector<std::uint8_t> active;
};

bool ThinShadowEnabled();
bool ThinDrawEnabled();
bool ThinStage(const ShaderRecompiler::IrResourcePlan& plan, std::span<const std::uint32_t> userData, std::uint64_t shaderBase, ThinStageWords& words, ShaderRecompiler::SrtReadTrace* trace = nullptr);
void ThinShadowStage(const ShaderRecompiler::IrResourcePlan& plan, std::span<const std::uint32_t> userData, std::uint64_t shaderBase, std::span<const std::uint32_t> capturedFlat, std::size_t stage = 0, std::size_t stages = 1, std::uint64_t drawShapeKey = 0);
std::uint64_t ThinImageWordsHash(const ShaderRecompiler::IrResourcePlan& plan, const ThinStageWords& words, std::uint64_t seed);

struct ThinShapeStage {
    std::shared_ptr<const ShaderRecompiler::IrResourcePlan> plan;
    DrawProgram program;
};
struct ThinShape {
    std::vector<ThinShapeStage> stages;
    mutable std::atomic<std::uint64_t> seen{0};
    mutable std::atomic<std::uint64_t> resumeAt{0};
    mutable std::atomic<std::uint32_t> tried{0};
    mutable std::atomic<std::uint32_t> useful{0};
    mutable std::atomic<std::uint32_t> suspensions{0};
};

struct ThinDrawEntry {
    std::shared_ptr<const DrawRecipe> recipe;
    std::shared_ptr<Graphics::ThinRecordMemo> memo = std::make_shared<Graphics::ThinRecordMemo>();
    Graphics::State state;
    std::vector<std::shared_ptr<const ShaderRecompiler::RecompileResult>> programs;
    std::vector<std::shared_ptr<const std::vector<ShaderRecompiler::RegisteredImageView>>> views;
    std::vector<Graphics::CompiledShader> stages;
    std::vector<std::vector<std::uint32_t>> shaderData;
    std::vector<std::vector<std::int32_t>> bufferSources;
    std::vector<std::vector<std::uint32_t>> bufferWord3;
    std::vector<std::vector<std::uint32_t>> bufferSourceWord3;
    std::vector<std::vector<std::uint32_t>> bufferSourceFields;
    std::vector<std::vector<std::uint32_t>> bufferKept;
    std::vector<std::vector<std::uint8_t>> bufferWritten;
    std::vector<std::vector<std::pair<std::uint32_t, std::int32_t>>> bufferTwins;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> stageReads;
    std::atomic<bool> dead{false};
    std::atomic<std::uint32_t> recorded{0};
    std::atomic<std::uint32_t> missed{0};
    std::atomic<std::uint32_t> streak{0};
    std::atomic<std::uint32_t> deadSeen{0};
    std::uint32_t retries = 0;
    bool refused = false;
};

struct ThinDrawWordsJob {
    std::vector<std::vector<std::uint32_t>> userData;
    std::vector<std::vector<std::uint32_t>> shaderData;
    std::vector<std::vector<std::uint32_t>> flat;
    std::vector<std::vector<std::uint32_t>> buffers;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> bufferWrites;
    std::vector<std::vector<ShaderRecompiler::DescriptorValue>> descriptors;
};

struct ThinTask {
    std::shared_ptr<const ThinShape> shape;
    std::uint64_t thinShape = 0;
    std::shared_ptr<ThinDrawWordsJob> job;
    Pm4::DrawParameters draw;
    std::shared_ptr<VulkanDevice> device;
    std::uint32_t queue = 0;
    std::uint32_t packetOpcode = 0;
    std::uint64_t epoch = 0;
    std::uint64_t writesLeftAt = 0;
    std::uint64_t retiredAt = 0;
    std::optional<std::uint64_t> borderColorTable;
    bool decoded = false;
    std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>> infos;
    std::vector<std::vector<std::uint64_t>> decodeAddresses;
};

struct ThinResult {
    enum class Status { Walker, NoEntry, Dead, Hit };
    Status status = Status::Walker;
    bool retry = false;
    std::uint64_t thinKey = 0;
    std::shared_ptr<ThinDrawEntry> entry;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> walked;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> reads;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
};

ThinResult ThinRun(const ThinTask& task, bool ordered);
void SetThinFinishHook(void (*hook)());
std::shared_ptr<const ThinDrawWordsJob>& ThinPendingJob();

void NoteThinPlan(const DrawProgram& program, std::shared_ptr<const ShaderRecompiler::IrResourcePlan> plan);
std::shared_ptr<const ShaderRecompiler::IrResourcePlan> ThinPlanFor(const DrawProgram& program);
std::uint64_t ThinShapeKey(std::uint64_t stateShape, std::uint64_t shaderSet, std::span<const std::uint32_t> auxiliary);
std::shared_ptr<const ThinShape> ThinShapeFor(std::uint64_t key);
void RegisterThinShape(std::uint64_t key, std::shared_ptr<const ThinShape> shape);
std::shared_ptr<ThinDrawEntry> ThinEntryFor(std::uint64_t key);
void RegisterThinEntry(std::uint64_t key, std::shared_ptr<ThinDrawEntry> entry);
std::uint64_t& ThinPendingKey();

enum class ThinEvent : std::uint8_t { Draw, NoShape, Walker, Pending, NoEntry, Dead, Hit, Recorded, Fallback, Registered, Refused, ShapeRegistered, Suspended, Count };
void NoteThin(ThinEvent event);
std::uint64_t ThinHits();
std::uint64_t ThinRecorded();

}

#endif
