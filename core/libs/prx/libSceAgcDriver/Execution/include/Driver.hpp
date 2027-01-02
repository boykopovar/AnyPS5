#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <cstddef>
#include <exception>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "SceShaders.hpp"

namespace AgcDriver {

void Submit(const Packet* packet, std::uint32_t queue);

class IPacketObserver;

struct AwaitedWait {
    std::uint64_t address = 0;
    std::uint64_t reference = 0;
    std::uint64_t mask = 0;
    std::uint32_t function = 0;
    std::uint32_t bytes = 0;
};

struct SkippedDispatchPrebuilds {
    std::uint64_t items = 0;
    std::uint64_t bytes = 0;
    std::uint64_t overBudget = 0;
    std::uint64_t itemLimit = 0;
    std::uint64_t byteLimit = 0;
};

struct SkippedDispatchCaptures {
    std::uint64_t submitted = 0;
    std::uint64_t preparations = 0;
    std::uint64_t prebuilt = 0;
    std::uint64_t present = 0;
    std::uint64_t refused = 0;
    std::uint64_t failed = 0;
    std::uint64_t abandoned = 0;
    std::uint64_t noPipeline = 0;
    std::uint64_t pendingGpuWrite = 0;
    std::uint64_t wouldWait = 0;
    std::uint64_t preparing = 0;
    std::uint64_t calls = 0;
    std::uint64_t noDevice = 0;
    std::uint64_t overBudget = 0;
    std::uint64_t programKeyLimit = 0;
    std::uint64_t retriesExhausted = 0;
    std::uint64_t closedSkips = 0;
    std::uint64_t waitPointsOnSkip = 0;
    std::uint64_t items = 0;
    std::uint64_t bytes = 0;
    std::uint64_t peakItems = 0;
    std::uint64_t peakBytes = 0;
    std::uint64_t trackedKeys = 0;
    std::uint64_t itemLimit = 0;
    std::uint64_t byteLimit = 0;
    std::uint64_t keysPerProgram = 0;
    std::uint64_t attemptsPerKey = 0;
    bool closed = false;
};

struct RetiredOwners {
    std::uint64_t color = 0;
    std::uint64_t depthOwners = 0;
    std::uint64_t depthSurfaces = 0;
    std::uint64_t depthPlanes = 0;
};

struct WorkCounters {
    std::uint64_t draws = 0;
    std::uint64_t dispatches = 0;
    std::uint64_t stampedBatches = 0;
    std::uint64_t stampedNanoseconds = 0;
    bool batchStamps = false;
};

struct DrawProfileTotals {
    static constexpr std::size_t MaxPhases = 16;
    bool enabled = false;
    std::uint64_t draws = 0;
    std::uint64_t drawPacketNanoseconds = 0;
    std::uint64_t dispatchPacketNanoseconds = 0;
    std::size_t phases = 0;
    std::array<const char*, MaxPhases> phaseNames{};
    std::array<double, MaxPhases> phaseMicroseconds{};
};

struct UnsettledQueue {
    std::uint32_t queue = 0;
    bool executing = false;
    std::uint64_t dword = 0;
    std::uint32_t opcode = 0;
    std::array<char, 32> packet{};
    std::uint64_t pending = 0;
};

struct PipelineBuildInFlight {
    std::uint64_t program = 0;
    std::uint64_t words = 0;
    std::uint64_t milliseconds = 0;
    bool ahead = false;
};

struct UnsettledState {
    static constexpr std::size_t MaxQueues = 16;
    static constexpr std::size_t MaxBuilds = 8;
    std::array<UnsettledQueue, MaxQueues> running{};
    std::size_t runningCount = 0;
    std::array<PipelineBuildInFlight, MaxBuilds> builds{};
    std::size_t buildCount = 0;
    std::uint64_t uncommittedQueue0 = 0;
    std::uint32_t runningWorkers = 0;
    std::uint32_t orderHolders = 0;
    bool drawPipelineBusy = false;
    bool drawFinisherBusy = false;
    bool queuedLabelsPending = false;
    bool completionsPending = false;
};

}

extern "C" void AgcDriverPrepareCommandWrite_nid_no_patch(std::uint64_t address, std::size_t bytes);
extern "C" void AgcDriverFlushGuestMemory_nid_no_patch(std::uint64_t address, std::size_t bytes, std::exception_ptr* failure);
extern "C" void AgcDriverGpuOwnedRanges_nid_no_patch(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, std::exception_ptr* failure);
extern "C" void AgcDriverResidentOwnersOver_nid_no_patch(std::uint64_t address, std::size_t bytes, bool gpuOnly, std::size_t* owners, std::exception_ptr* failure);
extern "C" void AgcDriverGuestMemoryChangedSince_nid_no_patch(std::uint64_t address, std::size_t bytes, std::uint64_t since, std::vector<std::pair<std::uint64_t, std::uint64_t>>& changed, std::uint64_t* generation, std::exception_ptr* failure);
extern "C" void AgcDriverRetireGpuOwners_nid_no_patch(std::uint64_t address, std::size_t bytes, AgcDriver::RetiredOwners* retired, std::exception_ptr* failure);
extern "C" void AgcDriverOmitGpuOwnersForTest_nid_no_patch(bool omit);
extern "C" void AgcDriverGuestMemoryTransaction_nid_no_patch(void (*body)(void* context), void* context, std::exception_ptr* failure);
extern "C" void AgcDriverSetGuestMemoryTransactionHookForTest_nid_no_patch(void (*hook)());
extern "C" void AgcDriverWaitIdle_nid_postfix();
extern "C" void AgcDriverResetReplayQueueState_nid_no_patch();
extern "C" void AgcDriverSetPacketObserver_nid_no_patch(AgcDriver::IPacketObserver* observer, std::exception_ptr* failure);
extern "C" void AgcDriverFinishObservedWork_nid_no_patch(std::uint32_t queue, std::exception_ptr* failure);
extern "C" void AgcDriverWaitSubmissionPaced_nid_postfix(std::uint32_t milliseconds);
extern "C" void AgcDriverSubmitGraphics_nid_postfix(std::uint32_t* commands, std::uint32_t dwords);
extern "C" void AgcDriverUseGcnShaders_nid_postfix();
extern "C" void AgcDriverRaiseWorkerThreadPriority_nid_postfix(const char* role);
extern "C" void AgcDriverLockVulkanLoader_nid_postfix();
extern "C" void AgcDriverUnlockVulkanLoader_nid_postfix();
extern "C" void AgcDriverShutdown_nid_postfix();
extern "C" void AgcDriverRequestScreenshot_nid_postfix();
extern "C" void AgcDriverTracePresent_nid_postfix(std::uint32_t width, std::uint32_t height);
extern "C" void AgcDriverWaitForVideoOutReopen_nid_no_patch(std::uint32_t handle, std::uint64_t address, std::size_t bytes);
extern "C" void AgcDriverSuspendPoint_nid_postfix();
extern "C" void AgcDriverWaitGnmSubmissionPaced_nid_postfix(std::uint32_t milliseconds);
extern "C" void AgcDriverSerialProgress_nid_postfix(std::uint64_t* accepted, std::uint64_t* completed);
extern "C" bool AgcDriverHoldSettled_nid_postfix(std::int64_t milliseconds);
extern "C" void AgcDriverReleaseSettled_nid_postfix();
extern "C" bool AgcDriverSettledHeld_nid_postfix();
extern "C" bool AgcDriverSettled_nid_postfix();
extern "C" void AgcDriverUnsettledState_nid_postfix(AgcDriver::UnsettledState* state);
extern "C" std::size_t AgcDriverAwaitedWaits_nid_postfix(AgcDriver::AwaitedWait* waits, std::size_t capacity);
extern "C" void AgcDriverTrackRewindTails_nid_postfix();
extern "C" bool AgcDriverRewindTailsUnread_nid_postfix();
extern "C" void AgcDriverCheckFailure_nid_postfix();
extern "C" void AgcDriverWaitForPipelineJournal_nid_postfix();
extern "C" void AgcDriverPipelineBuildProgress_nid_no_patch(std::uint64_t* building, std::uint64_t* built, std::uint64_t* replayDone, std::uint64_t* replayTotal);
extern "C" std::uint64_t AgcDriverDispatchesAdoptedAhead_nid_postfix();
extern "C" void AgcDriverSkippedDispatchPrebuilds_nid_postfix(AgcDriver::SkippedDispatchPrebuilds* counts);
extern "C" void AgcDriverSkippedDispatchCaptures_nid_postfix(AgcDriver::SkippedDispatchCaptures* counts);
extern "C" void AgcDriverSetSkippedCaptureHook_nid_postfix(void (*hook)(std::uint32_t stage));
extern "C" bool AgcDriverAwaitSkippedCaptures_nid_postfix(std::uint32_t milliseconds);
extern "C" std::uint64_t AgcDriverDispatchesRejectedAhead_nid_postfix();
extern "C" void AgcDriverWorkCounters_nid_postfix(AgcDriver::WorkCounters* counters);
extern "C" void AgcDriverRequestBatchStamps_nid_postfix();
extern "C" void AgcDriverProfileLine_nid_postfix(const char* line);
extern "C" void AgcDriverDrawProfileTotals_nid_no_patch(AgcDriver::DrawProfileTotals* totals);
extern "C" void AgcDriverSetAheadAdoptHook_nid_postfix(void (*hook)());
extern "C" void AgcDriverRegisterShader_nid_postfix(const Shader* shader);
extern "C" std::uint32_t AgcDriverInstructionWords_nid_postfix(std::span<const std::uint32_t> code, std::uint32_t index);
extern "C" void AgcDriverResolveShaderAbi_nid_postfix(const Shader* shader, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive);
extern "C" void AgcDriverResolveGraphicsStagesAbi_nid_postfix(std::span<const Shader* const> stages, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive);
extern "C" void AgcDriverResolveGraphicsAbi_nid_postfix(const Shader* vertex, const Shader* pixel, std::uint32_t primitiveType);
extern "C" void* AgcDriverStaticTable_nid_postfix();

#endif
