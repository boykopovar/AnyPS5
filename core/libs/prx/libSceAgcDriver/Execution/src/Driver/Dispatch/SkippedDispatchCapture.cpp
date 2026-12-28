#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/SkippedPrebuildBudget.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/WriteEvidence.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "Optimization/ResourceProgram.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace AgcDriver::DriverDetail {

namespace {

constexpr std::size_t ItemLimit = 64;
constexpr std::uint64_t ByteLimit = 256ull << 20u;
constexpr std::uint32_t KeysPerProgram = 4;
constexpr std::uint32_t AttemptsPerKey = 8;
constexpr std::size_t TrackedKeys = 16384;

enum Stage : std::uint32_t { PreparationStarted = 0, JobStarted = 1, JobMaterialized = 2, CaptureStarted = 3 };

struct Counter {
    std::atomic<std::uint64_t> value{0};
    void Add(std::uint64_t amount = 1) { value.fetch_add(amount, std::memory_order_relaxed); }
    std::uint64_t Load() const { return value.load(std::memory_order_relaxed); }
};

using ProgramKey = std::pair<std::uint64_t, std::uint64_t>;

struct Identity {
    ProgramKey program;
    std::uint32_t attempts = 0;
    std::uint32_t tickets = 0;
    bool capturing = false;
    bool settled = false;
    std::list<std::uint64_t>::iterator age;
};

struct SkippedCaptures {
    std::mutex mutex;
    std::condition_variable idle;
    std::unordered_map<std::uint64_t, Identity> identities;
    std::list<std::uint64_t> ages;
    std::map<ProgramKey, std::uint32_t> programKeys;
    std::size_t active = 0;
    std::size_t items = 0;
    std::atomic<std::uint64_t> bytes{0};
    std::size_t peakItems = 0;
    std::atomic<std::uint64_t> peakBytes{0};
    std::atomic<bool> closed{false};
    std::atomic<void (*)(std::uint32_t)> hook{nullptr};
    Counter submitted, preparations, prebuilt, present, refused, failed, abandoned, noPipeline, pendingGpuWrite, wouldWait, preparing, calls, noDevice, overBudget, programKeyLimit, retriesExhausted, closedSkips, waitPointsOnSkip;
};

SkippedCaptures& Captures() {
    static auto* captures = new SkippedCaptures();
    return *captures;
}

void RunHook(Stage stage) {
    if (const auto hook = Captures().hook.load(std::memory_order_acquire)) hook(stage);
}

bool ReserveBytes(SkippedCaptures& state, std::uint64_t amount) {
    auto held = state.bytes.load(std::memory_order_relaxed);
    do {
        if (amount > ByteLimit - held) return false;
    } while (!state.bytes.compare_exchange_weak(held, held + amount, std::memory_order_relaxed));
    auto peak = state.peakBytes.load(std::memory_order_relaxed);
    while (peak < held + amount && !state.peakBytes.compare_exchange_weak(peak, held + amount, std::memory_order_relaxed)) {}
    return true;
}

class Ticket {
public:
    Ticket(std::uint64_t bytes, std::uint64_t gate) : bytes(bytes), gate(gate) {}
    ~Ticket() {
        auto& state = Captures();
        if (job && !finished) state.abandoned.Add();
        std::lock_guard lock(state.mutex);
        --state.items;
        state.bytes.fetch_sub(bytes, std::memory_order_relaxed);
        if (const auto found = state.identities.find(gate); found != state.identities.end()) {
            auto& identity = found->second;
            if (--identity.tickets == 0 && !identity.capturing) --state.active;
        }
        state.idle.notify_all();
    }
    Ticket(const Ticket&) = delete;
    Ticket& operator=(const Ticket&) = delete;
    bool Reserve(std::uint64_t amount) {
        if (!ReserveBytes(Captures(), amount)) return false;
        bytes += amount;
        return true;
    }
    void BeginJob() { job = true; }
    void Settle(bool settled) {
        finished = true;
        auto& state = Captures();
        std::lock_guard lock(state.mutex);
        if (const auto found = state.identities.find(gate); found != state.identities.end() && settled) found->second.settled = true;
    }

private:
    std::uint64_t bytes;
    std::uint64_t gate;
    bool job = false;
    bool finished = false;
};

std::shared_ptr<Ticket> Admit(std::uint64_t bytes, std::uint64_t gate) {
    auto& state = Captures();
    std::unique_lock lock(state.mutex, std::try_to_lock);
    if (!lock.owns_lock() || state.closed.load(std::memory_order_acquire) || state.items >= ItemLimit || !ReserveBytes(state, bytes)) {
        state.overBudget.Add();
        return nullptr;
    }
    std::shared_ptr<Ticket> ticket;
    try {
        ticket = std::make_shared<Ticket>(bytes, gate);
    } catch (...) {
        state.bytes.fetch_sub(bytes, std::memory_order_relaxed);
        throw;
    }
    ++state.items;
    state.peakItems = std::max(state.peakItems, state.items);
    if (const auto found = state.identities.find(gate); found != state.identities.end()) ++found->second.tickets;
    return ticket;
}

enum class Admission { Admitted, Busy, Settled, ProgramLimit, Exhausted };

struct CaptureSlot {
    bool transferred = false;
    ~CaptureSlot() {
        if (transferred) return;
        auto& state = Captures();
        std::lock_guard lock(state.mutex);
        --state.active;
        state.idle.notify_all();
    }
};

Admission BeginAttempt(std::uint64_t gate, ProgramKey programKey) {
    auto& state = Captures();
    std::unique_lock lock(state.mutex, std::try_to_lock);
    if (!lock.owns_lock()) return Admission::Busy;
    auto found = state.identities.find(gate);
    if (found == state.identities.end()) {
        if (const auto program = state.programKeys.find(programKey); program != state.programKeys.end() && program->second >= KeysPerProgram) return Admission::ProgramLimit;
        while (state.identities.size() >= TrackedKeys) {
            auto oldest = std::find_if(state.ages.rbegin(), state.ages.rend(), [&](std::uint64_t key) {
                const auto& identity = state.identities.at(key);
                return !identity.capturing && identity.tickets == 0;
            });
            if (oldest == state.ages.rend()) return Admission::Busy;
            const auto evicted = state.identities.find(*oldest);
            if (const auto program = state.programKeys.find(evicted->second.program); program != state.programKeys.end() && --program->second == 0) state.programKeys.erase(program);
            state.ages.erase(evicted->second.age);
            state.identities.erase(evicted);
        }
        const auto [program, newProgram] = state.programKeys.try_emplace(programKey, 0);
        try {
            state.ages.push_front(gate);
        } catch (...) {
            if (newProgram) state.programKeys.erase(program);
            throw;
        }
        try {
            found = state.identities.emplace(gate, Identity{programKey, 0, 0, false, false, state.ages.begin()}).first;
        } catch (...) {
            state.ages.pop_front();
            if (newProgram) state.programKeys.erase(program);
            throw;
        }
        ++program->second;
    } else {
        state.ages.splice(state.ages.begin(), state.ages, found->second.age);
    }
    auto& identity = found->second;
    if (identity.settled) return Admission::Settled;
    if (identity.capturing || identity.tickets != 0) return Admission::Busy;
    if (identity.attempts >= AttemptsPerKey) {
        identity.settled = true;
        return Admission::Exhausted;
    }
    ++identity.attempts;
    identity.capturing = true;
    return Admission::Admitted;
}

void EndAttempt(std::uint64_t gate, bool settled) {
    auto& state = Captures();
    std::lock_guard lock(state.mutex);
    const auto found = state.identities.find(gate);
    if (found == state.identities.end() || !found->second.capturing) return;
    found->second.capturing = false;
    if (settled) found->second.settled = true;
    if (found->second.tickets == 0) {
        --state.active;
        state.idle.notify_all();
    }
}

void CountOutcome(VulkanDevice::ComputePrebuildOutcome outcome) {
    auto& state = Captures();
    switch (outcome) {
        case VulkanDevice::ComputePrebuildOutcome::Built: state.prebuilt.Add(); break;
        case VulkanDevice::ComputePrebuildOutcome::Present: state.present.Add(); break;
        case VulkanDevice::ComputePrebuildOutcome::Failed: state.failed.Add(); break;
        case VulkanDevice::ComputePrebuildOutcome::Pending: break;
    }
}

void RunPrebuild(const std::shared_ptr<Ticket>& ticket, const std::shared_ptr<VulkanDevice>& localDevice, const ShaderRecompiler::PreparedShaderInvocation& rebound, const std::shared_ptr<const ShaderRecompiler::ResourceCapture>& capture, std::uint64_t address) {
    auto& state = Captures();
    auto outcome = VulkanDevice::ComputePrebuildOutcome::Failed;
    try {
        RunHook(JobStarted);
        if (state.closed.load(std::memory_order_acquire)) return;
        auto result = rebound.Materialize(*capture);
        if (const auto limit = MaxComputeSpirvWords(); limit != 0 && result->spirv.size() > limit) throw std::runtime_error("above APS5_MAX_COMPUTE_SPIRV_WORDS");
        RunHook(JobMaterialized);
        if (state.closed.load(std::memory_order_acquire)) return;
        if (SessionSkippedPrebuilds().Admit(Graphics::DescribedPipelineIdentity(*result), result->spirv.size() * sizeof(std::uint32_t)) == SkippedPrebuildBudget::Admission::Full) {
            state.overBudget.Add();
            ticket->Settle(true);
            return;
        }
        outcome = localDevice->PrebuildComputePipeline(*result, address, {.settleAhead = false});
    } catch (...) {
        outcome = VulkanDevice::ComputePrebuildOutcome::Failed;
    }
    CountOutcome(outcome);
    ticket->Settle(outcome != VulkanDevice::ComputePrebuildOutcome::Pending);
}

void CountRefusal(GuestMemory::WaitRefusal reason) {
    auto& state = Captures();
    state.refused.Add();
    switch (reason) {
        case GuestMemory::WaitRefusal::PendingWrite: state.pendingGpuWrite.Add(); break;
        case GuestMemory::WaitRefusal::Preparation: state.preparing.Add(); break;
        case GuestMemory::WaitRefusal::Callees: state.calls.Add(); break;
        case GuestMemory::WaitRefusal::Budget: state.overBudget.Add(); break;
        default: state.wouldWait.Add(); break;
    }
}

}

ShaderMemory::PendingWrite Driver::prebuildPendingWrite(std::uint64_t address, std::size_t bytes, std::span<std::byte>) {
    if ((DrawPipeline::Active() || DrawFinisher::OnFinisherThread()) && DrawPipeline::Queue0().Busy() && DrawPipeline::Queue0().Overlaps(address, bytes)) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::PendingWrite);
    PendingView pending;
    pending.Load();
    if (pending.Overlaps(address, bytes)) GuestMemory::RefuseWait(GuestMemory::WaitRefusal::PendingWrite);
    return ShaderMemory::PendingWrite::None;
}

void Driver::prebuildSkippedDispatch(const QueueState& queue, std::uint32_t initiator, const Submission& submission) {
    if (!SkippedDispatchPrebuildEnabled()) return;
    auto& state = Captures();
    struct WaitPoints {
        std::uint64_t before = GuestMemory::ThreadWaitPoints();
        ~WaitPoints() {
            if (const auto after = GuestMemory::ThreadWaitPoints(); after != before) Captures().waitPointsOnSkip.Add(after - before);
        }
    } waitPoints;
    if (state.closed.load(std::memory_order_acquire)) {
        state.closedSkips.Add();
        return;
    }
    const auto address = (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20c)) << 8u) | (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20d) & 0xffu) << 40u);
    if ((initiator & 0x20u) != 0 || SkippedShader(address) || RefusedDispatch(address)) {
        state.noPipeline.Add();
        return;
    }
    auto localDevice = device.Load();
    if (localDevice == nullptr) {
        state.noDevice.Add();
        return;
    }
    if (!IdleComputePrebuildsPossible()) return;
    {
        std::unique_lock lock(state.mutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        if (state.closed.load(std::memory_order_acquire)) {
            state.closedSkips.Add();
            return;
        }
        if (state.active >= ItemLimit || state.bytes.load(std::memory_order_relaxed) >= ByteLimit) {
            state.overBudget.Add();
            return;
        }
        ++state.active;
    }
    CaptureSlot slot;
    const auto userCount = (readRegister(queue.shader, 0x213) >> 1u) & 0x1fu;
    std::vector<std::uint32_t> userData;
    userData.reserve(userCount);
    for (std::uint32_t i = 0; i < userCount; ++i) userData.push_back(readUserData(queue.shader, 0x240 + i));
    auto gate = dispatchKey(address, initiator, {}, userData, queue.shader, false, false, {});
    gate = mixDispatchKey(gate, localDevice->Serial());
    std::shared_ptr<const ShaderSnapshot> shader;
    GuestMemory::RefuseWaits refuse;
    try {
        if (submission.shaders != nullptr) shader = RegisteredProgram(*submission.shaders, address, {0});
        gate = mixDispatchKey(gate, shader ? shader->prepared->id : 0);
        if (!shader) {
            shader = ReadRawShader(address);
            for (const auto word : shader->code) gate = mixDispatchKey(gate, word);
        }
    } catch (const std::exception&) {
        if (refuse.Refused() != GuestMemory::WaitRefusal::None) CountRefusal(refuse.Refused());
        else state.failed.Add();
        return;
    }
    switch (BeginAttempt(gate, {address, localDevice->Serial()})) {
        case Admission::Admitted: slot.transferred = true; break;
        case Admission::ProgramLimit: state.programKeyLimit.Add(); return;
        case Admission::Exhausted: state.retriesExhausted.Add(); return;
        case Admission::Busy:
        case Admission::Settled: return;
    }
    bool settled = false;
    try {
        RunHook(CaptureStarted);
        SpeculativePreparation preparation([gate](std::size_t bytes) -> std::shared_ptr<void> {
            auto ticket = Admit(bytes, gate);
            if (ticket != nullptr) Captures().preparations.Add();
            return ticket;
        }, [] {
            RunHook(PreparationStarted);
            if (Captures().closed.load(std::memory_order_acquire)) throw std::runtime_error("the skipped dispatch prebuilds are closed");
        }, localDevice);
        const auto& snapshot = *shader;
        require(snapshot.type == 0, "compute program refers to a non-compute shader");
        const auto compute = Graphics::DecodeComputeStageInfo(queue.shader, snapshot.header);
        const auto codeOffset = static_cast<std::size_t>((address - snapshot.codeAddress) / sizeof(std::uint32_t));
        const auto code = std::span(snapshot.code).subspan(codeOffset);
        if (matchesFillKernel(code, userData, compute)) {
            state.noPipeline.Add();
            EndAttempt(gate, true);
            return;
        }
        const std::array<ShaderRecompiler::MemoryRegion, 2> memoryRegions{{{snapshot.codeAddress, std::as_bytes(std::span(snapshot.code))}, {snapshot.headerAddress, snapshot.header}}};
        const auto memory = std::span(memoryRegions).first(snapshot.header.empty() ? 1u : 2u);
        ShaderRecompiler::RecompileRequest request{
            {ShaderRecompiler::ShaderStage::Compute, address, code, snapshot.headerAddress, snapshot.header},
            {(initiator & 0x8000u) != 0 ? 32u : 64u, 0, userData, compute, std::nullopt, std::nullopt, memory, DispatchFloatMode(snapshot, queue.shader)},
            localDevice->ComputeTarget((initiator & 0x8000u) != 0 ? 32u : 64u),
            {0, 0, 0, 128u}
        };
        if (const auto rsrc1 = queue.shader.find(0x212); rsrc1 != queue.shader.end()) {
            const auto vectorGranule = request.context.waveSize == 32u ? 8u : 4u;
            if (SplitTableCallPartsFor(request, ((rsrc1->second & 0x3fu) + 1u) * vectorGranule, {}) != nullptr) {
                state.calls.Add();
                EndAttempt(gate, true);
                return;
            }
        }
        const auto liftPlan = dispatchLiftPlan(shader, codeOffset, address);
        request.context.liftedOffsets = liftPlan;
        std::shared_ptr<const PreparedShaderState::UserDataLink> linking;
        auto invocation = InvocationFor(snapshot, codeOffset, request, true, &linking);
        auto ticket = Admit(code.size() * sizeof(std::uint32_t) + snapshot.header.size() + userData.size() * sizeof(std::uint32_t), gate);
        if (ticket == nullptr) {
            EndAttempt(gate, false);
            return;
        }
        auto shaderMemory = std::make_shared<ShaderMemory>(memory, &prebuildPendingWrite, &observePendingWrite, hookWaitCounter(), &prebuildPendingWrite);
        shaderMemory->LimitPages([reserving = ticket.get()](std::size_t size) { return reserving->Reserve(size); });
        std::shared_ptr<const ShaderRecompiler::ResourceCapture> capture;
        try {
            capture = CaptureInvocation(*shaderMemory, snapshot, codeOffset, request, invocation, &linking);
        } catch (const std::exception&) {
            if (refuse.Refused() == GuestMemory::WaitRefusal::None) throw;
        }
        if (refuse.Refused() != GuestMemory::WaitRefusal::None) {
            CountRefusal(refuse.Refused());
            EndAttempt(gate, false);
            return;
        }
        const auto captured = shaderMemory->Regions();
        const auto& source = invocation.Request();
        std::uint64_t copied = source.context.linkedCallFallbacks.size_bytes() + (std::max(source.shader.code.size(), code.size()) - code.size()) * sizeof(std::uint32_t);
        for (const auto& region : captured) copied += region.bytes.size();
        if (!ticket->Reserve(copied)) {
            state.overBudget.Add();
            EndAttempt(gate, false);
            return;
        }
        ticket->BeginJob();
        const auto owned = std::shared_ptr<const OwnedRecompileRequest>(OwnRecompileRequest(source, captured));
        const auto rebound = std::make_shared<const ShaderRecompiler::PreparedShaderInvocation>(invocation.Rebound(owned->request));
        std::function<void()> job = [ticket, localDevice, owned, rebound, capture, shaderMemory, address] { RunPrebuild(ticket, localDevice, *rebound, capture, address); };
        ticket.reset();
        if (!SubmitIdleComputePrebuild(std::move(job))) {
            EndAttempt(gate, false);
            return;
        }
        state.submitted.Add();
    } catch (const DrawCompilePending&) {
        if (refuse.Refused() != GuestMemory::WaitRefusal::None) CountRefusal(refuse.Refused());
        else state.preparing.Add();
    } catch (const std::exception&) {
        if (refuse.Refused() != GuestMemory::WaitRefusal::None) {
            CountRefusal(refuse.Refused());
        } else {
            state.failed.Add();
            settled = true;
        }
    }
    EndAttempt(gate, settled);
}

void Driver::CloseSkippedCaptures() {
    Captures().closed.store(true, std::memory_order_release);
}

bool Driver::AwaitSkippedCaptures(std::chrono::milliseconds limit) {
    auto& state = Captures();
    std::unique_lock lock(state.mutex);
    return state.idle.wait_for(lock, limit, [&] { return state.active == 0; });
}

void Driver::SetSkippedCaptureHook(void (*hook)(std::uint32_t stage)) {
    Captures().hook.store(hook, std::memory_order_release);
}

SkippedDispatchCaptures Driver::SkippedCaptureCounts() {
    auto& state = Captures();
    SkippedDispatchCaptures counts;
    counts.submitted = state.submitted.Load();
    counts.preparations = state.preparations.Load();
    counts.prebuilt = state.prebuilt.Load();
    counts.present = state.present.Load();
    counts.refused = state.refused.Load();
    counts.failed = state.failed.Load();
    counts.abandoned = state.abandoned.Load();
    counts.noPipeline = state.noPipeline.Load();
    counts.pendingGpuWrite = state.pendingGpuWrite.Load();
    counts.wouldWait = state.wouldWait.Load();
    counts.preparing = state.preparing.Load();
    counts.calls = state.calls.Load();
    counts.noDevice = state.noDevice.Load();
    counts.overBudget = state.overBudget.Load();
    counts.programKeyLimit = state.programKeyLimit.Load();
    counts.retriesExhausted = state.retriesExhausted.Load();
    counts.closedSkips = state.closedSkips.Load();
    counts.waitPointsOnSkip = state.waitPointsOnSkip.Load();
    counts.itemLimit = ItemLimit;
    counts.byteLimit = ByteLimit;
    counts.keysPerProgram = KeysPerProgram;
    counts.attemptsPerKey = AttemptsPerKey;
    counts.closed = state.closed.load(std::memory_order_acquire);
    std::lock_guard lock(state.mutex);
    counts.items = state.items;
    counts.bytes = state.bytes.load(std::memory_order_relaxed);
    counts.peakItems = state.peakItems;
    counts.peakBytes = state.peakBytes.load(std::memory_order_relaxed);
    counts.trackedKeys = state.identities.size();
    return counts;
}

}

extern "C" void AgcDriverSkippedDispatchCaptures_nid_postfix(AgcDriver::SkippedDispatchCaptures* counts) {
    if (counts != nullptr) *counts = AgcDriver::DriverDetail::Driver::SkippedCaptureCounts();
}

extern "C" void AgcDriverSetSkippedCaptureHook_nid_postfix(void (*hook)(std::uint32_t stage)) {
    AgcDriver::DriverDetail::Driver::SetSkippedCaptureHook(hook);
}

extern "C" bool AgcDriverAwaitSkippedCaptures_nid_postfix(std::uint32_t milliseconds) {
    return AgcDriver::DriverDetail::Driver::AwaitSkippedCaptures(std::chrono::milliseconds(milliseconds));
}
