#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/ThinDraw.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawRegisterKey.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "ThreadOwned.hpp"
#include <algorithm>
#include <cstring>
#include <functional>
#include "Optimization/SrtWalker/SrtTape.hpp"
#include "Optimization/DescriptorBindingBuilder.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <unordered_set>
#include <unordered_map>
#include <shared_mutex>
#include <array>
#include <x86intrin.h>

namespace AgcDriver::DriverDetail {

bool ThinShadowEnabled() {
    static const bool enabled = std::getenv("APS5_THIN_SHADOW") != nullptr;
    return enabled;
}

bool ThinDrawEnabled() {
    static const bool enabled = [] {
        if (std::getenv("APS5_NO_THIN_DRAW") != nullptr) return false;
#ifdef _WIN32
        return true;
#else
        return std::getenv("APS5_THIN_DRAW") != nullptr;
#endif
    }();
    return enabled;
}

bool ThinStage(const ShaderRecompiler::IrResourcePlan& plan, std::span<const std::uint32_t> userData, std::uint64_t shaderBase, ThinStageWords& words, ShaderRecompiler::SrtReadTrace* trace) {
    const auto* tape = ShaderRecompiler::Detail::SrtTape::For(plan);
    if (tape == nullptr) return false;
    ShaderRecompiler::SrtRuntime sides;
    sides.userData = userData;
    sides.shaderBase = shaderBase;
    sides.readTrace = trace;
    sides.accessible = [](void*, std::uint64_t address, std::uint64_t bytes) { return GuestMemory::Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes)); };
    if (!tape->RunFlat(plan, userData, shaderBase, true, words.descriptors, words.flat, words.active, &sides)) return false;
    words.flat.resize(words.flat.size() + plan.guardedSrtSlots.size(), 0u);
    return true;
}

namespace {

struct alignas(64) ThinEventCounter {
    std::atomic<std::uint64_t> value{0};
};

struct ThinRegistry {
    std::shared_mutex mutex;
    std::unordered_map<std::uint64_t, std::shared_ptr<const ThinShape>> shapes;
    std::unordered_map<std::uint64_t, std::shared_ptr<ThinDrawEntry>> entries;
    alignas(64) std::atomic<std::uint64_t> version{1};
    std::array<ThinEventCounter, static_cast<std::size_t>(ThinEvent::Count)> events{};
};

template <typename TValue>
struct ThinLookupCache {
    std::uint64_t version = 0;
    std::unordered_map<std::uint64_t, TValue> found;
};

ThinRegistry& Registry() {
    static ThinRegistry registry;
    return registry;
}

}

namespace {

struct ThinPlanEntry {
    std::weak_ptr<const ShaderSnapshot> snapshot;
    std::uint64_t codeOffset = 0;
    std::uint64_t codeAddress = 0;
    std::uint64_t userDataBase = 0;
    std::uint64_t firstUserSgpr = 0;
    std::uint64_t stage = 0;
    std::shared_ptr<const ShaderRecompiler::IrResourcePlan> plan;
};

constexpr std::size_t ThinPlanCapacity = 4096;

struct ThinPlans {
    std::shared_mutex mutex;
    std::unordered_map<std::uint64_t, ThinPlanEntry> byCode;
};

ThinPlans& Plans() {
    static ThinPlans plans;
    return plans;
}

std::uint64_t planKey(const DrawProgram& program) {
    auto key = 0xcbf29ce484222325ull;
    const auto mix = [&](std::uint64_t value) { key = (key ^ value) * 0x100000001b3ull; };
    mix(reinterpret_cast<std::uintptr_t>(program.snapshot.get()));
    mix(program.codeOffset);
    mix(program.binary.codeAddress);
    mix(program.userDataBase);
    mix(program.firstUserSgpr);
    mix(static_cast<std::uint64_t>(program.binary.stage));
    return key;
}

bool planMatches(const ThinPlanEntry& entry, const DrawProgram& program) {
    if (entry.snapshot.expired() || entry.snapshot.owner_before(program.snapshot) || program.snapshot.owner_before(entry.snapshot)) return false;
    return entry.codeOffset == program.codeOffset && entry.codeAddress == program.binary.codeAddress && entry.userDataBase == program.userDataBase && entry.firstUserSgpr == program.firstUserSgpr && entry.stage == static_cast<std::uint64_t>(program.binary.stage);
}

}

void NoteThinPlan(const DrawProgram& program, std::shared_ptr<const ShaderRecompiler::IrResourcePlan> plan) {
    if (plan == nullptr) return;
    const auto key = planKey(program);
    auto& plans = Plans();
    {
        std::shared_lock lock(plans.mutex);
        const auto found = plans.byCode.find(key);
        if (found != plans.byCode.end() && planMatches(found->second, program)) return;
    }
    std::unique_lock lock(plans.mutex);
    if (plans.byCode.size() >= ThinPlanCapacity && !plans.byCode.contains(key)) {
        std::erase_if(plans.byCode, [](const auto& item) { return item.second.snapshot.expired(); });
        if (plans.byCode.size() >= ThinPlanCapacity) plans.byCode.clear();
    }
    plans.byCode.insert_or_assign(key, ThinPlanEntry{program.snapshot, program.codeOffset, program.binary.codeAddress, program.userDataBase, program.firstUserSgpr, static_cast<std::uint64_t>(program.binary.stage), std::move(plan)});
}

std::shared_ptr<const ShaderRecompiler::IrResourcePlan> ThinPlanFor(const DrawProgram& program) {
    auto& plans = Plans();
    std::shared_lock lock(plans.mutex);
    const auto found = plans.byCode.find(planKey(program));
    return found != plans.byCode.end() && planMatches(found->second, program) ? found->second.plan : nullptr;
}

std::uint64_t ThinShapeKey(std::uint64_t stateShape, std::uint64_t shaderSet, std::span<const std::uint32_t> auxiliary) {
    auto key = (stateShape ^ shaderSet) * 0x100000001b3ull | 1u;
    for (const auto word : auxiliary) key = (key ^ word) * 0x100000001b3ull;
    return key | 1u;
}

std::shared_ptr<const ThinShape> ThinShapeFor(std::uint64_t key) {
    auto& registry = Registry();
    thread_local ThinLookupCache<std::shared_ptr<const ThinShape>>* cacheSlot = nullptr;
    auto& cache = ShaderRecompiler::ThreadOwned(cacheSlot);
    const auto version = registry.version.load(std::memory_order_acquire);
    if (cache.version != version) {
        cache.found.clear();
        cache.version = version;
    } else if (const auto hit = cache.found.find(key); hit != cache.found.end()) {
        return hit->second;
    }
    std::shared_ptr<const ThinShape> shape;
    {
        std::shared_lock lock(registry.mutex);
        const auto found = registry.shapes.find(key);
        if (found != registry.shapes.end()) shape = found->second;
    }
    if (cache.found.size() < 65536) cache.found.emplace(key, shape);
    return shape;
}

void RegisterThinShape(std::uint64_t key, std::shared_ptr<const ThinShape> shape) {
    auto& registry = Registry();
    std::unique_lock lock(registry.mutex);
    if (registry.shapes.emplace(key, std::move(shape)).second) NoteThin(ThinEvent::ShapeRegistered);
    registry.version.fetch_add(1, std::memory_order_acq_rel);
}

std::shared_ptr<ThinDrawEntry> ThinEntryFor(std::uint64_t key) {
    auto& registry = Registry();
    thread_local ThinLookupCache<std::shared_ptr<ThinDrawEntry>>* cacheSlot = nullptr;
    auto& cache = ShaderRecompiler::ThreadOwned(cacheSlot);
    const auto version = registry.version.load(std::memory_order_acquire);
    if (cache.version != version) {
        cache.found.clear();
        cache.version = version;
    } else if (const auto hit = cache.found.find(key); hit != cache.found.end()) {
        return hit->second;
    }
    std::shared_ptr<ThinDrawEntry> entry;
    {
        std::shared_lock lock(registry.mutex);
        const auto found = registry.entries.find(key);
        if (found != registry.entries.end()) entry = found->second;
    }
    if (cache.found.size() < 65536) cache.found.emplace(key, entry);
    return entry;
}

void RegisterThinEntry(std::uint64_t key, std::shared_ptr<ThinDrawEntry> entry) {
    auto& registry = Registry();
    std::unique_lock lock(registry.mutex);
    if (registry.entries.size() >= 16384u && !registry.entries.contains(key)) {
        std::erase_if(registry.entries, [](const auto& item) { return item.second->dead.load(std::memory_order_relaxed); });
        if (registry.entries.size() >= 16384u) registry.entries.clear();
    }
    const bool dead = entry->dead.load(std::memory_order_relaxed);
    registry.entries[key] = std::move(entry);
    registry.version.fetch_add(1, std::memory_order_acq_rel);
    if (!dead) NoteThin(ThinEvent::Registered);
}

std::uint64_t& ThinPendingKey() {
    thread_local std::uint64_t key = 0;
    return key;
}

std::shared_ptr<const ThinDrawWordsJob>& ThinPendingJob() {
    thread_local std::shared_ptr<const ThinDrawWordsJob>* jobSlot = nullptr;
    auto& job = ShaderRecompiler::ThreadOwned(jobSlot);
    return job;
}

std::uint64_t ThinHits() {
    return Registry().events[static_cast<std::size_t>(ThinEvent::Hit)].value.load(std::memory_order_relaxed);
}

std::uint64_t ThinRecorded() {
    return Registry().events[static_cast<std::size_t>(ThinEvent::Recorded)].value.load(std::memory_order_relaxed);
}

void NoteThin(ThinEvent event) {
    auto& events = Registry().events;
    events[static_cast<std::size_t>(event)].value.fetch_add(1, std::memory_order_relaxed);
    if (event != ThinEvent::Draw) return;
    const auto draws = events[static_cast<std::size_t>(ThinEvent::Draw)].value.load(std::memory_order_relaxed);
    if (draws % 100000u != 0u) return;
    static constexpr std::array<const char*, static_cast<std::size_t>(ThinEvent::Count)> names{"draws", "no-shape", "walker-refused", "pending-write", "no-template", "dead", "hits", "recorded", "fallback", "templates", "refused-templates", "shapes", "suspended"};
    std::fprintf(stderr, "[thin-draw]");
    for (std::size_t index = 0; index < names.size(); ++index) std::fprintf(stderr, " %s %llu", names[index], static_cast<unsigned long long>(events[index].value.load(std::memory_order_relaxed)));
    std::fprintf(stderr, "\n");
}

namespace {

std::uint32_t ThinBufferFields(const std::uint32_t* words) {
    ShaderRecompiler::DescriptorValue value;
    std::copy_n(words, 4u, value.dwords.begin());
    value.dwordCount = 4u;
    const auto fields = ShaderRecompiler::BufferSpecializationFields(value);
    return fields.word1 | fields.misalignment | (fields.tail << 2u) | (fields.present ? 8u : 0u);
}

}

std::uint64_t ThinImageWordsHash(const ShaderRecompiler::IrResourcePlan& plan, const ThinStageWords& words, std::uint64_t seed) {
    auto hash = seed;
    const auto mix = [&](std::uint64_t value) { hash = (hash ^ value) * 0x100000001b3ull; };
    const auto& sources = plan.materializationSources;
    const auto hashSource = [&](std::uint32_t source) {
        for (std::size_t index = 0; index < sources.size() && index < words.descriptors.size(); ++index) {
            if (sources[index] != source) continue;
            const auto& value = words.descriptors[index];
            for (std::uint32_t dword = 0; dword < value.dwordCount; ++dword) mix(value.dwords[dword]);
            return;
        }
        mix(0xffffffffull);
    };
    for (const auto& image : plan.info.images) hashSource(image.source);
    for (const auto& sampler : plan.info.samplers) hashSource(sampler.source);
    for (const auto& buffer : plan.info.buffers) {
        if (buffer.written || buffer.atomic) hashSource(buffer.source);
    }
    return hash;
}

void ThinShadowStage(const ShaderRecompiler::IrResourcePlan& plan, std::span<const std::uint32_t> userData, std::uint64_t shaderBase, std::span<const std::uint32_t> capturedFlat, std::size_t stage, std::size_t stages, std::uint64_t drawShapeKey) {
    static std::atomic<std::uint64_t> stages_{0}, ran{0}, matched{0}, differed{0}, refused{0}, nanoseconds{0};
    thread_local ThinStageWords* wordsSlot = nullptr;
    auto& words = ShaderRecompiler::ThreadOwned(wordsSlot);
    const auto start = std::chrono::steady_clock::now();
    const bool ok = ThinStage(plan, userData, shaderBase, words);
    nanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()), std::memory_order_relaxed);
    if (!ok) refused.fetch_add(1, std::memory_order_relaxed);
    else {
        ran.fetch_add(1, std::memory_order_relaxed);
        const bool same = words.flat.size() == capturedFlat.size() && std::equal(words.flat.begin(), words.flat.end(), capturedFlat.begin());
        (same ? matched : differed).fetch_add(1, std::memory_order_relaxed);
    }
    {
        static thread_local std::uint64_t drawHash = 0;
        static thread_local bool drawOk = true;
        if (stage == 0) {
            drawHash = 0xcbf29ce484222325ull ^ drawShapeKey;
            drawOk = true;
        }
        drawOk = drawOk && ok;
        if (ok) drawHash = ThinImageWordsHash(plan, words, drawHash);
        if (stage + 1u == stages && drawShapeKey != 0) {
            static std::mutex mutex;
            static std::unordered_set<std::uint64_t> seen;
            static std::uint64_t draws = 0, hits = 0, refusedDraws = 0;
            std::lock_guard lock(mutex);
            ++draws;
            if (!drawOk) ++refusedDraws;
            else if (!seen.insert(drawHash).second) ++hits;
            if (draws % 100000u == 0u) std::fprintf(stderr, "[thin] %llu draws: template key repeats %.1f%%, %zu distinct templates, %llu draws refused by the walker\n", static_cast<unsigned long long>(draws), 100.0 * static_cast<double>(hits) / static_cast<double>(draws), seen.size(), static_cast<unsigned long long>(refusedDraws));
        }
    }
    const auto count = stages_.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (count % 200000u == 0u) std::fprintf(stderr, "[thin] %llu stages: walker %.0f ns per stage, %llu ran (%llu flat words equal to the capture's, %llu differ), %llu refused\n", static_cast<unsigned long long>(count), static_cast<double>(nanoseconds.load()) / static_cast<double>(count), static_cast<unsigned long long>(ran.load()), static_cast<unsigned long long>(matched.load()), static_cast<unsigned long long>(differed.load()), static_cast<unsigned long long>(refused.load()));
}

}

namespace AgcDriver::DriverDetail {

namespace {

std::uint32_t thinRegister(const Registers& registers, std::uint32_t offset) {
    const auto found = registers.find(offset);
    return found == registers.end() ? 0u : found->second;
}

bool thinUserData(const QueueState& queue, const DrawProgram& program, std::vector<std::uint32_t>& userData) {
    const auto resources = program.nullPixel ? 0u : thinRegister(queue.shader, program.resourceRegister);
    const auto count = ((resources >> 1u) & 0x1fu) | (((resources >> 27u) & 1u) << 5u);
    if (count > 32u) return false;
    userData.resize(count);
    for (std::uint32_t index = 0; index < count; ++index) userData[index] = readUserData(queue.shader, program.userDataBase + index);
    return true;
}

std::vector<std::uint32_t> roleWords(const ShaderRecompiler::RecompileResult& program, ShaderRecompiler::DescriptorRole role) {
    for (const auto& binding : program.bindings) {
        if (binding.role == role) return binding.guestDescriptor;
    }
    return {};
}

}

std::uint64_t& DrawEntryTsc() {
    static thread_local std::uint64_t tsc = 0;
    return tsc;
}

namespace {

struct WorkerTicks {
    std::array<std::uint64_t, 15> ticks{};
    std::array<std::uint64_t, 15> pending{};
    std::uint64_t mark = 0;
    std::uint64_t count = 0;
    bool active = false;
};

WorkerTicks& workerTicks() {
    static thread_local WorkerTicks ticks;
    return ticks;
}

bool workerTicksEnabled() {
    static const bool enabled = std::getenv("APS5_WORKER_TICKS") != nullptr;
    return enabled;
}

void workerTick(std::size_t index) {
    auto& ticks = workerTicks();
    if (!ticks.active) return;
    const auto now = __rdtsc();
    ticks.pending[index] += now - ticks.mark;
    ticks.mark = now;
}

struct WorkerTickScope {
    bool counted = false;
    WorkerTickScope() {
        if (!workerTicksEnabled()) return;
        auto& ticks = workerTicks();
        ticks.active = true;
        ticks.pending = {};
        ticks.mark = __rdtsc();
        if (DrawEntryTsc() != 0 && DrawEntryTsc() < ticks.mark) ticks.pending[14] = ticks.mark - DrawEntryTsc();
    }
    ~WorkerTickScope() {
        auto& ticks = workerTicks();
        if (!ticks.active) return;
        ticks.active = false;
        if (!counted) return;
        for (std::size_t index = 0; index < ticks.ticks.size(); ++index) ticks.ticks[index] += ticks.pending[index];
        if ((++ticks.count & 0x3ffffu) != 0) return;
        static const char* names[] = {"shape", "walk", "decode", "pending", "entry", "words", "reads", "closure", "enqueue", "job", "p:merge", "p:queue", "p:finisher", "p:snapshot", "prologue"};
        std::fprintf(stderr, "[worker-ticks] %llu thin draws, us/draw:", static_cast<unsigned long long>(ticks.count));
        double total = 0;
        for (std::size_t index = 0; index < ticks.ticks.size(); ++index) {
            const auto us = static_cast<double>(ticks.ticks[index]) / 3600.0 / static_cast<double>(ticks.count);
            total += us;
            std::fprintf(stderr, " %s %.2f", names[index], us);
        }
        std::fprintf(stderr, " = %.2f%c", total, 10);
    }
};

}

namespace {

struct ThinGate {
    std::atomic<std::uint64_t> seen{0};
    std::atomic<std::uint64_t> resumeAt{0};
    std::atomic<std::uint32_t> tried{0};
    std::atomic<std::uint32_t> served{0};
    std::atomic<std::uint32_t> suspensions{0};
};

ThinGate& Gate() {
    static ThinGate gate;
    return gate;
}

bool ThinGateOpen() {
    constexpr std::uint32_t window = 4096;
    auto& gate = Gate();
    const auto seen = gate.seen.fetch_add(1, std::memory_order_relaxed);
    if (seen < gate.resumeAt.load(std::memory_order_relaxed)) return false;
    if (gate.tried.fetch_add(1, std::memory_order_relaxed) + 1u != window) return true;
    gate.tried.store(0, std::memory_order_relaxed);
    if (gate.served.exchange(0, std::memory_order_relaxed) * 16u >= window) {
        gate.suspensions.store(0, std::memory_order_relaxed);
        return true;
    }
    const auto suspensions = std::min(gate.suspensions.fetch_add(1, std::memory_order_relaxed), 6u);
    gate.resumeAt.store(seen + (std::uint64_t{window} << suspensions), std::memory_order_relaxed);
    return true;
}

}

std::shared_ptr<ThinTask> Driver::thinPrepare(QueueState& queue, const Submission& submission, std::span<const std::uint32_t> packet, const Pm4::DrawParameters& draw, const std::shared_ptr<VulkanDevice>& localDevice, std::uint64_t& thinShape, bool decodeNow) {
    const auto retiredAt = DrawPipeline::Queue0().Retired();
    const auto writesLeftAt = Graphics::Recorder::LeftWritesSequence();
    NoteThin(ThinEvent::Draw);
    if (!ThinGateOpen()) {
        NoteThin(ThinEvent::Suspended);
        return nullptr;
    }
    std::uint64_t stateShape = 0;
    static_cast<void>(RegisterStateKey(queue, false, true, &stateShape, nullptr));
    const std::array<std::uint32_t, 4> auxiliary{thinRegister(queue.shader, 0x082u), thinRegister(queue.shader, 0x083u), thinRegister(queue.shader, 0x102u), thinRegister(queue.shader, 0x103u)};
    thinShape = ThinShapeKey(stateShape, DrawShaderSetKey(queue, *submission.shaders), auxiliary);
    auto shape = ThinShapeFor(thinShape);
    if (shape == nullptr) {
        NoteThin(ThinEvent::NoShape);
        return nullptr;
    }
    if (shape->seen.fetch_add(1, std::memory_order_relaxed) < shape->resumeAt.load(std::memory_order_relaxed)) {
        NoteThin(ThinEvent::Suspended);
        return nullptr;
    }
    workerTick(0);
    auto task = std::make_shared<ThinTask>();
    task->shape = std::move(shape);
    task->thinShape = thinShape;
    task->writesLeftAt = writesLeftAt;
    task->retiredAt = retiredAt;
    task->borderColorTable = Graphics::BorderColorTableBase(queue.context, Graphics::GraphicsBorderColorBase);
    task->job = std::make_shared<ThinDrawWordsJob>();
    auto& job = task->job;
    const auto stages = task->shape->stages.size();
    job->userData.resize(stages);
    job->flat.resize(stages);
    job->descriptors.resize(stages);
    for (std::size_t index = 0; index < stages; ++index) {
        if (!thinUserData(queue, task->shape->stages[index].program, job->userData[index])) {
            NoteThin(ThinEvent::Walker);
            return nullptr;
        }
    }
    task->draw = draw;
    task->device = localDevice;
    task->queue = submission.queue;
    task->packetOpcode = (packet[0] >> 8u) & 0xffu;
    task->epoch = DrawPipeline::EpochToken().load(std::memory_order_relaxed);
    if (decodeNow) {
        task->decoded = true;
        task->infos.resize(stages);
        task->decodeAddresses.resize(stages);
        for (std::size_t index = 0; index < stages; ++index) {
            const auto& stage = task->shape->stages[index];
            if (stage.program.binary.stage == ShaderRecompiler::ShaderStage::Fragment || stage.program.binary.header.empty()) continue;
            thread_local std::vector<Graphics::DecodeRead>* decodeReadsSlot = nullptr;
            auto& decodeReads = ShaderRecompiler::ThreadOwned(decodeReadsSlot);
            decodeReads.clear();
            try {
                task->infos[index] = DecodeOrderedVertexStageInfo(stage.program.binary.header, stage.program.binary.headerAddress, job->userData[index], decodeReads, 8u - stage.program.firstUserSgpr);
            } catch (const std::exception&) {
                NoteThin(ThinEvent::Walker);
                return nullptr;
            }
            for (const auto& read : decodeReads) {
                for (std::uint32_t offset = 0; offset < std::max(read.size, 4u); offset += 4u) task->decodeAddresses[index].push_back(read.address + offset);
            }
        }
    }
    workerTick(9);
    return task;
}

ThinResult ThinRun(const ThinTask& task, bool ordered) {
    ThinResult result;
    const auto& shape = task.shape;
    const auto& job = task.job;
    const auto& draw = task.draw;
    const auto stages = shape->stages.size();
    thread_local ThinStageWords* wordsSlot = nullptr;
    auto& words = ShaderRecompiler::ThreadOwned(wordsSlot);
    thread_local ShaderRecompiler::SrtReadTrace* traceSlot = nullptr;
    auto& trace = ShaderRecompiler::ThreadOwned(traceSlot);
    trace.leaves.clear();
    trace.otherReads.clear();
    auto key = 0xcbf29ce484222325ull ^ task.thinShape;
    for (std::size_t index = 0; index < stages; ++index) {
        const auto& stage = shape->stages[index];
        if (!ThinStage(*stage.plan, job->userData[index], stage.program.binary.codeAddress, words, &trace)) {
            result.status = ThinResult::Status::Walker;
            return result;
        }
        job->flat[index] = words.flat;
        job->descriptors[index] = words.descriptors;
        key = ThinImageWordsHash(*stage.plan, words, key);
        workerTick(1);
        if (stage.program.binary.stage != ShaderRecompiler::ShaderStage::Fragment && !stage.program.binary.header.empty()) {
            thread_local std::vector<Graphics::DecodeRead>* decodeReadsSlot = nullptr;
            auto& decodeReads = ShaderRecompiler::ThreadOwned(decodeReadsSlot);
            decodeReads.clear();
            std::optional<ShaderRecompiler::ShaderVertexStageInfo> info;
            if (task.decoded) info = task.infos[index];
            else try {
                info = ordered ? DecodeOrderedVertexStageInfo(stage.program.binary.header, stage.program.binary.headerAddress, job->userData[index], decodeReads, 8u - stage.program.firstUserSgpr) : Graphics::DecodeVertexStageInfo(stage.program.binary.header, stage.program.binary.headerAddress, job->userData[index], &decodeReads, false, 8u - stage.program.firstUserSgpr);
            } catch (const std::exception&) {
                result.status = ThinResult::Status::Walker;
                return result;
            }
            const auto mixBytes = [&](const void* data, std::size_t bytes) {
                const auto* byte = static_cast<const unsigned char*>(data);
                for (std::size_t at = 0; at < bytes; ++at) key = (key ^ byte[at]) * 0x100000001b3ull;
            };
            if (info.has_value()) {
                const auto count = std::min<std::size_t>(info->resourcesNum, ShaderRecompiler::ShaderVertexStageInfo::MaxResources);
                mixBytes(&info->resourcesNum, sizeof(info->resourcesNum));
                mixBytes(info->resources.data(), count * sizeof(info->resources[0]));
                mixBytes(info->resourcesDst.data(), count * sizeof(info->resourcesDst[0]));
                mixBytes(&info->fetchAttribReg, sizeof(info->fetchAttribReg));
                mixBytes(&info->fetchBufferReg, sizeof(info->fetchBufferReg));
                mixBytes(&info->fetchEmbedded, sizeof(info->fetchEmbedded));
            }
            if (task.decoded) trace.otherReads.insert(trace.otherReads.end(), task.decodeAddresses[index].begin(), task.decodeAddresses[index].end());
            else {
                for (const auto& read : decodeReads) {
                    for (std::uint32_t offset = 0; offset < std::max(read.size, 4u); offset += 4u) trace.otherReads.push_back(read.address + offset);
                }
            }
        }
        workerTick(2);
    }
    result.thinKey = key | 1u;
    if (workerTicksEnabled()) {
        std::uint64_t inputs = task.thinShape * 0x9e3779b97f4a7c15ull;
        for (const auto& user : job->userData) {
            for (const auto word : user) inputs = (inputs ^ word) * 0x100000001b3ull;
            inputs = (inputs ^ 0xffu) * 0x100000001b3ull;
        }
        thread_local std::unordered_map<std::uint64_t, std::uint64_t>* seenInputsSlot = nullptr;
        auto& seenInputs = ShaderRecompiler::ThreadOwned(seenInputsSlot);
        thread_local std::uint64_t seenCount = 0, repeated = 0, sameResult = 0;
        ++seenCount;
        if (const auto found = seenInputs.find(inputs); found != seenInputs.end()) {
            ++repeated;
            if (found->second == result.thinKey) ++sameResult;
        }
        if (seenInputs.size() > 1000000) seenInputs.clear();
        seenInputs[inputs] = result.thinKey;
        if ((seenCount & 0x3ffffu) == 0) std::fprintf(stderr, "[walk-repeat] %llu walks: %llu repeat an earlier shape and user words, %llu of them with the same key%c", static_cast<unsigned long long>(seenCount), static_cast<unsigned long long>(repeated), static_cast<unsigned long long>(sameResult), 10);
    }
    auto& walked = result.walked;
    const auto walk = [&](std::uint64_t address) {
        if (!walked.empty() && address >= walked.back().first && address <= walked.back().second) {
            walked.back().second = std::max(walked.back().second, address + 4);
            return;
        }
        if (!walked.empty() && address + 4 == walked.back().first) {
            walked.back().first = address;
            return;
        }
        walked.emplace_back(address, address + 4);
    };
    for (const auto& [slot, address] : trace.leaves) walk(address);
    for (const auto address : trace.otherReads) walk(address);
    workerTick(3);
    auto entry = ThinEntryFor(result.thinKey);
    if (entry == nullptr) {
        result.status = ThinResult::Status::NoEntry;
        return result;
    }
    if (entry->dead.load(std::memory_order_relaxed)) {
        result.status = ThinResult::Status::Dead;
        result.retry = entry->deadSeen.fetch_add(1, std::memory_order_relaxed) + 1u >= (entry->refused ? 1u << std::min(entry->retries, 16u) : 64u << std::min(entry->retries, 10u));
        return result;
    }
    if (entry->stages.size() != stages) {
        result.status = ThinResult::Status::Dead;
        result.retry = true;
        return result;
    }
    workerTick(4);
    job->shaderData.resize(stages);
    for (std::size_t index = 0; index < stages; ++index) {
        auto& data = job->shaderData[index];
        data = entry->shaderData[index];
        const auto& forwarded = entry->programs[index]->shaderDataUserWords;
        const auto& user = job->userData[index];
        for (std::size_t slot = 0; slot < forwarded.size() && slot < data.size(); ++slot) {
            if (forwarded[slot] < user.size()) data[slot] = user[forwarded[slot]];
        }
    }
    job->buffers.resize(stages);
    for (std::size_t index = 0; index < stages && index < entry->bufferSources.size(); ++index) {
        auto& words = job->buffers[index];
        const auto& sources = entry->bufferSources[index];
        const auto& descriptors = job->descriptors[index];
        words.resize(sources.size() * 4u);
        for (std::size_t element = 0; element < sources.size(); ++element) {
            const auto source = sources[element];
            if (source == -3) {
                words[element * 4u + 0u] = entry->bufferKept[index][element * 3u + 0u];
                words[element * 4u + 1u] = entry->bufferKept[index][element * 3u + 1u];
                words[element * 4u + 2u] = entry->bufferKept[index][element * 3u + 2u];
            } else if (source <= -10) {
                const auto reg = static_cast<std::size_t>(-10 - source);
                const auto& user = job->userData[index];
                if (reg + 3u > user.size()) {
                    result.status = ThinResult::Status::Walker;
                    return result;
                }
                std::copy_n(user.begin() + static_cast<std::ptrdiff_t>(reg), 3, words.begin() + static_cast<std::ptrdiff_t>(element * 4u));
                if (reg + 3u >= user.size() || user[reg + 3u] != entry->bufferSourceWord3[index][element] || ThinBufferFields(words.data() + element * 4u) != entry->bufferSourceFields[index][element]) {
                    result.status = ThinResult::Status::Walker;
                    return result;
                }
            } else if (source < 0 || static_cast<std::size_t>(source) >= descriptors.size() || descriptors[static_cast<std::size_t>(source)].dwordCount < 4u) {
                result.status = ThinResult::Status::Walker;
                return result;
            } else {
                const auto& value = descriptors[static_cast<std::size_t>(source)];
                if (value.dwords[3] != entry->bufferSourceWord3[index][element] || ThinBufferFields(value.dwords.data()) != entry->bufferSourceFields[index][element]) {
                    result.status = ThinResult::Status::Walker;
                    return result;
                }
                std::copy_n(value.dwords.begin(), 3, words.begin() + static_cast<std::ptrdiff_t>(element * 4u));
            }
            words[element * 4u + 3u] = entry->bufferWord3[index][element];
        }
        if (index >= entry->bufferTwins.size()) continue;
        for (const auto& [element, twin] : entry->bufferTwins[index]) {
            const std::uint32_t* other = nullptr;
            if (twin <= -10) {
                const auto reg = static_cast<std::size_t>(-10 - twin);
                if (reg + 3u <= job->userData[index].size()) other = job->userData[index].data() + reg;
            } else if (twin >= 0 && static_cast<std::size_t>(twin) < descriptors.size() && descriptors[static_cast<std::size_t>(twin)].dwordCount >= 4u) {
                other = descriptors[static_cast<std::size_t>(twin)].dwords.data();
            }
            if (other == nullptr || (static_cast<std::size_t>(element) + 1u) * 4u > words.size() || !std::equal(other, other + 3, words.begin() + static_cast<std::ptrdiff_t>(element * 4u))) {
                result.status = ThinResult::Status::Walker;
                return result;
            }
        }
    }
    workerTick(5);
    result.reads.reserve(entry->stageReads.size() + 1u);
    if (draw.indexed && draw.indexSize != 0 && draw.indexCount != 0 && draw.indexAddress != 0) result.reads.emplace_back(draw.indexAddress, draw.indexAddress + static_cast<std::uint64_t>(draw.indexCount) * draw.indexSize);
    result.reads.insert(result.reads.end(), entry->stageReads.begin(), entry->stageReads.end());
    result.writes = entry->writes;
    job->bufferWrites.clear();
    for (std::size_t index = 0; index < job->buffers.size() && index < entry->bufferWritten.size(); ++index) {
        const auto& words = job->buffers[index];
        for (std::size_t element = 0; element < entry->bufferWritten[index].size() && (element + 1u) * 4u <= words.size(); ++element) {
            const ShaderRecompiler::ShaderBufferResource descriptor{{words[element * 4u], words[element * 4u + 1u], words[element * 4u + 2u], words[element * 4u + 3u]}};
            const auto base = descriptor.Base48();
            const auto readBytes = descriptor.GetSize();
            if (base != 0 && readBytes != 0 && readBytes <= std::numeric_limits<std::uint64_t>::max() - base) result.reads.emplace_back(base, base + readBytes);
            if (!entry->bufferWritten[index][element]) continue;
            const auto writtenBytes = descriptor.Type() == 3u ? static_cast<std::uint64_t>(descriptor.NumRecords()) : readBytes;
            if (base != 0 && writtenBytes != 0) job->bufferWrites.emplace_back(base, base + writtenBytes);
        }
    }
    result.writes.insert(result.writes.end(), job->bufferWrites.begin(), job->bufferWrites.end());
    result.entry = std::move(entry);
    result.status = ThinResult::Status::Hit;
    workerTick(6);
    return result;
}

namespace {

bool foldThinOffsets(const ThinTask& task, const ThinDrawEntry& entry, Pm4::DrawParameters& draw) {
    if (entry.stages.empty() || entry.stages.front().program == nullptr || task.shape->stages.empty() || task.job->userData.empty()) return true;
    const auto& main = *entry.stages.front().program;
    if (main.vertexOffsetSgpr < 0 && main.instanceOffsetSgpr < 0) return true;
    const auto first = task.shape->stages.front().program.firstUserSgpr;
    const auto& user = task.job->userData.front();
    const auto word = [&](std::int32_t sgpr, std::uint32_t& value) {
        if (static_cast<std::uint32_t>(sgpr) < first || static_cast<std::uint32_t>(sgpr) - first >= user.size()) return false;
        value = user[static_cast<std::uint32_t>(sgpr) - first];
        return true;
    };
    if (main.vertexOffsetSgpr >= 0) {
        std::uint32_t offset = 0;
        if (!word(main.vertexOffsetSgpr, offset)) return false;
        if (draw.indexed) {
            const auto sum = static_cast<std::int64_t>(static_cast<std::int32_t>(draw.firstVertex)) + static_cast<std::int32_t>(offset);
            if (sum < std::numeric_limits<std::int32_t>::min() || sum > std::numeric_limits<std::int32_t>::max()) return false;
            draw.firstVertex = static_cast<std::uint32_t>(static_cast<std::int32_t>(sum));
        } else {
            if (offset > std::numeric_limits<std::uint32_t>::max() - draw.firstVertex) return false;
            draw.firstVertex += offset;
        }
    }
    if (main.instanceOffsetSgpr >= 0 && !word(main.instanceOffsetSgpr, draw.firstInstance)) return false;
    return true;
}

}

namespace {

std::atomic<void (*)()> thinFinishHook{nullptr};

void noteShapeOutcome(const ThinShape& shape, bool useful) {
    constexpr std::uint32_t window = 256;
    if (useful) shape.useful.fetch_add(1, std::memory_order_relaxed);
    if (shape.tried.fetch_add(1, std::memory_order_relaxed) + 1u != window) return;
    const auto served = shape.useful.exchange(0, std::memory_order_relaxed);
    shape.tried.store(0, std::memory_order_relaxed);
    if (served * 4u >= window) {
        shape.suspensions.store(0, std::memory_order_relaxed);
        return;
    }
    const auto suspensions = std::min(shape.suspensions.fetch_add(1, std::memory_order_relaxed), 8u);
    shape.resumeAt.store(shape.seen.load(std::memory_order_relaxed) + (std::uint64_t{window} << suspensions), std::memory_order_relaxed);
}

}

void SetThinFinishHook(void (*hook)()) {
    thinFinishHook.store(hook, std::memory_order_release);
}

bool Driver::thinFinish(const ThinTask& task, ThinResult& result, std::shared_ptr<const ThinDrawWordsJob>& thinJob) {
    const bool done = thinFinishOutcome(task, result, thinJob);
    if (done) Gate().served.fetch_add(1, std::memory_order_relaxed);
    if (done || result.status == ThinResult::Status::Walker || (result.status == ThinResult::Status::Dead && !result.retry)) noteShapeOutcome(*task.shape, done);
    return done;
}

bool Driver::thinFinishOutcome(const ThinTask& task, ThinResult& result, std::shared_ptr<const ThinDrawWordsJob>& thinJob) {
    if (result.status == ThinResult::Status::Walker) {
        NoteThin(ThinEvent::Walker);
        return false;
    }
    if (const auto hook = thinFinishHook.load(std::memory_order_acquire)) hook();
    const auto& walked = result.walked;
    workerTick(10);
    bool queued = DrawFinisher::Busy() && DrawFinisher::Get().PendingOverlapsAny(walked);
    workerTick(11);
    queued = queued || DrawPipeline::Queue0().WrittenSinceRetired(task.retiredAt, walked);
    workerTick(12);
    const auto pendingWrites = queued ? nullptr : Graphics::Recorder::PendingWriteSnapshot();
    workerTick(13);
    if (queued || std::any_of(walked.begin(), walked.end(), [&](const auto& range) { return Graphics::Recorder::SnapshotOverlaps(pendingWrites.get(), range.first, static_cast<std::size_t>(range.second - range.first)); }) || Graphics::Recorder::WritesLeftSince(task.writesLeftAt, walked)) {
        NoteThin(ThinEvent::Pending);
        result.thinKey = 0;
        return false;
    }
    if (result.status == ThinResult::Status::NoEntry) {
        NoteThin(ThinEvent::NoEntry);
        thinJob = task.job;
        return false;
    }
    if (result.status == ThinResult::Status::Dead) {
        NoteThin(ThinEvent::Dead);
        if (result.retry) thinJob = task.job;
        else result.thinKey = 0;
        return false;
    }
    auto draw = task.draw;
    if (!foldThinOffsets(task, *result.entry, draw)) {
        NoteThin(ThinEvent::Walker);
        return false;
    }
    NoteThin(ThinEvent::Hit);
    auto writes = std::move(result.writes);
    auto reads = std::move(result.reads);
    const auto localDevice = task.device;
    const auto entry = result.entry;
    const auto job = task.job;
    const auto commitQueue = task.queue;
    const auto commitPacket = task.packetOpcode;
    const auto epoch = task.epoch;
    const auto borderColorTable = task.borderColorTable;
    auto commit = std::make_shared<std::function<void()>>([this, localDevice, entry, draw, job, commitQueue, commitPacket, epoch, borderColorTable] {
        DrawPipeline::FollowEpoch(epoch);
        GuestMemory::SetCurrentPacket(commitPacket, commitQueue);
        commitThinDraw(localDevice, commitQueue, *entry, draw, *job, borderColorTable);
    });
    workerTick(7);
    if (DrawFinisher::Busy()) {
        DrawFinisher::Pending held;
        held.unknown = false;
        held.writes = writes;
        DrawFinisher::Get().Enqueue([commit, writes = std::move(writes), reads = std::move(reads)]() mutable {
            DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Draw, [commit] { (*commit)(); }, std::move(writes), 0, {}, std::move(reads), true);
        }, std::move(held));
    } else {
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Draw, [commit] { (*commit)(); }, std::move(writes), 0, {}, std::move(reads), true);
    }
    workerTick(8);
    return true;
}

bool Driver::thinDraw(QueueState& queue, const Submission& submission, std::span<const std::uint32_t> packet, const Pm4::DrawParameters& draw, const std::shared_ptr<VulkanDevice>& localDevice, std::uint64_t& thinKey, std::uint64_t& thinShape, std::shared_ptr<const ThinDrawWordsJob>& thinJob) {
    WorkerTickScope tickScope;
    const auto task = thinPrepare(queue, submission, packet, draw, localDevice, thinShape);
    if (task == nullptr) return false;
    auto result = ThinRun(*task, true);
    const bool done = thinFinish(*task, result, thinJob);
    thinKey = result.thinKey;
    if (!done) return false;
    tickScope.counted = true;
    return true;
}

namespace {

struct WrapTicks {
    std::array<std::uint64_t, 8> ticks{};
    std::array<std::uint64_t, 8> pending{};
    bool thin = false;
    std::uint64_t mark = 0;
    std::uint64_t count = 0;
    void at(std::size_t index) {
        const auto now = __rdtsc();
        pending[index] += now - mark;
        mark = now;
        if (index == 0) thin = true;
    }
};

bool wrapTicksEnabled() {
    static const bool enabled = std::getenv("APS5_WRAP_TICKS") != nullptr;
    return enabled;
}

WrapTicks& wrapTicks() {
    static thread_local WrapTicks ticks;
    return ticks;
}

}

void NoteCommitWrap(std::size_t index) {
    if (wrapTicksEnabled()) wrapTicks().at(index);
}

void BeginCommitWrap() {
    if (wrapTicksEnabled()) wrapTicks().mark = __rdtsc();
}

void EndCommitWrap() {
    if (!wrapTicksEnabled()) return;
    auto& wrap = wrapTicks();
    wrap.at(7);
    const bool thin = wrap.thin;
    wrap.thin = false;
    for (std::size_t index = 0; index < wrap.ticks.size(); ++index) {
        if (thin) wrap.ticks[index] += wrap.pending[index];
        wrap.pending[index] = 0;
    }
    if (!thin) return;
    if ((++wrap.count & 0x3ffffu) != 0) return;
    static const char* names[] = {"enter", "lock", "labels+writers", "words", "recipe", "submit-due", "unwind", "retire"};
    std::fprintf(stderr, "[commit-wrap] %llu draws, us/draw:", static_cast<unsigned long long>(wrap.count));
    double total = 0;
    for (std::size_t index = 0; index < wrap.ticks.size(); ++index) {
        const auto us = static_cast<double>(wrap.ticks[index]) / 3600.0 / static_cast<double>(wrap.count);
        total += us;
        std::fprintf(stderr, " %s %.2f", names[index], us);
    }
    std::fprintf(stderr, " = %.2f%c", total, 10);
}

void Driver::commitThinDraw(std::shared_ptr<VulkanDevice> localDevice, std::uint32_t queue, ThinDrawEntry& entry, const Pm4::DrawParameters& draw, const ThinDrawWordsJob& job, std::optional<std::uint64_t> borderColorTable) {
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Draw);
    NoteCommitWrap(0);
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    NoteCommitWrap(1);
    if (auto current = device.Load(); current != nullptr && current != localDevice) localDevice = std::move(current);
    struct SubmitDue {
        Driver& driver;
        const std::shared_ptr<VulkanDevice>& device;
        ~SubmitDue() noexcept(false) {
            if (std::uncaught_exceptions() == 0) driver.submitDueAfterCommit(device.get());
        }
    } submitDue{*this, localDevice};
    struct SubmitMark {
        ~SubmitMark() { NoteCommitWrap(4); }
    } submitMark;
    recordLabelsForPacket(localDevice.get(), queue);
    for (const auto& [begin, end] : job.bufferWrites) noteForeignWriter(begin, end, queue);
    NoteCommitWrap(2);
    const auto spans = [](const std::vector<std::vector<std::uint32_t>>& words) {
        std::vector<std::span<const std::uint32_t>> result;
        result.reserve(words.size());
        for (const auto& item : words) result.emplace_back(item);
        return result;
    };
    const auto userData = spans(job.userData);
    const auto shaderData = spans(job.shaderData);
    const auto flat = spans(job.flat);
    const auto buffers = spans(job.buffers);
    const Graphics::ThinDrawWords words{userData, shaderData, flat, buffers};
    Graphics::SetThinDrawWords(&words);
    NoteCommitWrap(3);
    RecipeOutcome outcome = RecipeOutcome::Rebuild;
    try {
        outcome = localDevice->DrawFromRecipe(entry.state, draw, entry.stages, {}, entry.recipe, nullptr);
    } catch (...) {
        Graphics::SetThinDrawWords(nullptr);
        throw;
    }
    Graphics::SetThinDrawWords(nullptr);
    if (outcome == RecipeOutcome::Recorded) {
        if (entry.recorded.fetch_add(1, std::memory_order_relaxed) + 1u >= 1024u) {
            entry.recorded.store(512u, std::memory_order_relaxed);
            entry.missed.store(entry.missed.load(std::memory_order_relaxed) / 2u, std::memory_order_relaxed);
        }
        entry.streak.store(0, std::memory_order_relaxed);
        NoteThin(ThinEvent::Recorded);
        return;
    }
    const auto missed = entry.missed.fetch_add(1, std::memory_order_relaxed) + 1u;
    const auto streak = entry.streak.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (streak >= 4u || (missed >= 4u && missed * 4u >= missed + entry.recorded.load(std::memory_order_relaxed))) entry.dead.store(true, std::memory_order_relaxed);
    NoteThin(ThinEvent::Fallback);
    std::vector<std::shared_ptr<ShaderRecompiler::RecompileResult>> owned;
    std::vector<Graphics::CompiledShader> stages = entry.stages;
    for (std::size_t index = 0; index < stages.size(); ++index) {
        auto copy = std::make_shared<ShaderRecompiler::RecompileResult>(*entry.programs[index]);
        const auto& forwarded = copy->shaderDataUserWords;
        for (std::size_t slot = 0; slot < forwarded.size() && (slot + 1) * sizeof(std::uint32_t) <= copy->pushConstants.size(); ++slot) {
            if (forwarded[slot] < job.userData[index].size()) std::memcpy(copy->pushConstants.data() + slot * sizeof(std::uint32_t), &job.userData[index][forwarded[slot]], sizeof(std::uint32_t));
        }
        std::size_t bufferWord = 0;
        for (auto& binding : copy->bindings) {
            if (binding.role == ShaderRecompiler::DescriptorRole::ShaderData) binding.guestDescriptor = job.shaderData[index];
            if (binding.role == ShaderRecompiler::DescriptorRole::FlattenedSrt) binding.guestDescriptor = job.flat[index];
            if (binding.role == ShaderRecompiler::DescriptorRole::GuestBuffers && index < job.buffers.size()) {
                const auto words = static_cast<std::size_t>(binding.count) * 4u;
                const auto& all = job.buffers[index];
                if (bufferWord + words <= all.size()) binding.guestDescriptor.assign(all.begin() + static_cast<std::ptrdiff_t>(bufferWord), all.begin() + static_cast<std::ptrdiff_t>(bufferWord + words));
                bufferWord += words;
            }
        }
        stages[index].program = copy.get();
        owned.push_back(std::move(copy));
    }
    localDevice->Draw(entry.state, draw, stages, {}, nullptr, nullptr, 0, nullptr, borderColorTable);
}

void Driver::registerThinShape(std::uint64_t key, std::span<const DrawProgram> programs, std::span<const StageCapture> captures, std::span<const std::optional<ShaderRecompiler::ShaderVertexStageInfo>> vertexInfos) {
    static std::array<std::atomic<std::uint64_t>, 9> reasons{};
    const auto refuse = [](std::size_t reason) {
        const auto count = reasons[reason].fetch_add(1, std::memory_order_relaxed) + 1u;
        if ((count & 0x3fffu) == 1u) std::fprintf(stderr, "[thin-shape] calls %llu, refused: sizes %llu, no capture %llu, no plan %llu, merged %llu, tail %llu, hidden %llu, vertex info %llu, table %llu\n", static_cast<unsigned long long>(reasons[8].load()), static_cast<unsigned long long>(reasons[0].load()), static_cast<unsigned long long>(reasons[1].load()), static_cast<unsigned long long>(reasons[2].load()), static_cast<unsigned long long>(reasons[3].load()), static_cast<unsigned long long>(reasons[4].load()), static_cast<unsigned long long>(reasons[5].load()), static_cast<unsigned long long>(reasons[6].load()), static_cast<unsigned long long>(reasons[7].load()));
    };
    const auto hasTable = [](const ShaderRecompiler::IrResourcePlan& p) {
        for (const auto& image : p.info.images) {
            if (image.table != ShaderRecompiler::NoTable) return true;
        }
        for (const auto& sampler : p.info.samplers) {
            if (sampler.table != ShaderRecompiler::NoTable) return true;
        }
        return false;
    };
    reasons[8].fetch_add(1, std::memory_order_relaxed);
    if (key == 0 || ThinShapeFor(key) != nullptr) return;
    if (programs.size() != captures.size()) return refuse(0);
    auto shape = std::make_shared<ThinShape>();
    for (std::size_t index = 0; index < programs.size(); ++index) {
        const auto& program = programs[index];
        const auto& capture = captures[index].capture;
        const auto plan = capture != nullptr && capture->plan != nullptr ? capture->plan : ThinPlanFor(program);
        if (plan == nullptr) return refuse(capture == nullptr ? 1 : 2);
        if (hasTable(*plan)) return refuse(7);
        if (program.merged) return refuse(3);
        if (program.tailContinuation != nullptr) return refuse(4);
        if (program.hiddenUserWords != 0) return refuse(5);
        shape->stages.push_back({plan, program});
    }
    RegisterThinShape(key, std::move(shape));
}

void Driver::registerThinEntry(std::uint64_t key, const std::shared_ptr<const DrawRecipe>& recipe, const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages, const ThinDrawWordsJob* job) {
    if (key == 0 || recipe == nullptr) return;
    static std::array<std::atomic<std::uint64_t>, 11> reasons{};
    const auto refuse = [key](std::size_t reason) {
        NoteThin(ThinEvent::Refused);
        const auto previous = ThinEntryFor(key);
        if (previous == nullptr || previous->dead.load(std::memory_order_relaxed)) {
            auto dead = std::make_shared<ThinDrawEntry>();
            if (previous != nullptr) dead->retries = previous->retries + 1u;
            dead->refused = previous == nullptr || previous->refused;
            dead->dead.store(true, std::memory_order_relaxed);
            RegisterThinEntry(key, std::move(dead));
        }
        const auto count = reasons[reason].fetch_add(1, std::memory_order_relaxed) + 1u;
        if ((count & 0xfffu) == 1u) std::fprintf(stderr, "[thin-template] refused: stages %llu, vertex attributes %llu, template gone %llu, patches %llu, slot %llu, role %llu, size %llu, guest buffer %llu, program %llu\n", static_cast<unsigned long long>(reasons[0].load()), static_cast<unsigned long long>(reasons[1].load()), static_cast<unsigned long long>(reasons[2].load()), static_cast<unsigned long long>(reasons[6].load()), static_cast<unsigned long long>(reasons[7].load()), static_cast<unsigned long long>(reasons[8].load()), static_cast<unsigned long long>(reasons[9].load()), static_cast<unsigned long long>(reasons[10].load()), static_cast<unsigned long long>(reasons[4].load()));
    };
    if (graphics.quadList || graphics.stages.mesh.has_value() || graphics.stages.tessellation || graphics.stages.tessellationGeometry || graphics.tessellationCapture != nullptr) return refuse(0);
    auto entry = std::make_shared<ThinDrawEntry>();
    if (const auto previous = ThinEntryFor(key); previous != nullptr && previous->dead.load(std::memory_order_relaxed)) entry->retries = previous->retries + 1u;
    entry->recipe = recipe;
    entry->state = graphics;
    entry->stages.assign(stages.begin(), stages.end());
    std::vector<std::vector<std::uint32_t>> flat;
    std::vector<std::vector<std::uint32_t>> userData;
    for (auto& stage : entry->stages) {
        if (stage.program == nullptr) return refuse(4);
        auto program = std::make_shared<const ShaderRecompiler::RecompileResult>(*stage.program);
        stage.program = program.get();
        if (stage.registeredImageViews != nullptr) {
            auto views = std::make_shared<const std::vector<ShaderRecompiler::RegisteredImageView>>(*stage.registeredImageViews);
            stage.registeredImageViews = views.get();
            entry->views.push_back(std::move(views));
        }
        entry->shaderData.push_back(roleWords(*program, ShaderRecompiler::DescriptorRole::ShaderData));
        flat.push_back(roleWords(*program, ShaderRecompiler::DescriptorRole::FlattenedSrt));
        userData.emplace_back();
        entry->programs.push_back(std::move(program));
    }
    const auto resources = recipe->templateRef.lock();
    std::vector<std::span<const std::uint32_t>> userSpans, dataSpans, flatSpans;
    for (std::size_t index = 0; index < entry->stages.size(); ++index) {
        userSpans.emplace_back(userData[index]);
        dataSpans.emplace_back(entry->shaderData[index]);
        flatSpans.emplace_back(flat[index]);
    }
    const Graphics::ThinDrawWords words{userSpans, dataSpans, flatSpans};
    if (resources == nullptr) return refuse(2);
    if (int why = 0; !resources->ThinEligible(words, &why)) return refuse(5 + static_cast<std::size_t>(why));
    entry->bufferSources.resize(entry->stages.size());
    entry->bufferWord3.resize(entry->stages.size());
    entry->bufferSourceWord3.resize(entry->stages.size());
    entry->bufferSourceFields.resize(entry->stages.size());
    entry->bufferKept.resize(entry->stages.size());
    entry->bufferWritten.resize(entry->stages.size());
    entry->bufferTwins.resize(entry->stages.size());
    for (std::size_t index = 0; index < entry->stages.size(); ++index) {
        for (const auto& binding : entry->programs[index]->bindings) {
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                std::int32_t found = -1;
                const auto element4 = static_cast<std::uint32_t>(entry->bufferSources[index].size());
                if (job != nullptr && index < job->descriptors.size() && (static_cast<std::size_t>(element) + 1u) * 4u <= binding.guestDescriptor.size()) {
                    const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
                    const auto& descriptors = job->descriptors[index];
                    const auto match = [&](std::int32_t source) {
                        if (found == -1) found = source;
                        else entry->bufferTwins[index].emplace_back(element4, source);
                    };
                    for (std::size_t source = 0; source < descriptors.size(); ++source) {
                        const auto& value = descriptors[source];
                        if (value.dwordCount < 4u || !std::equal(words, words + 3, value.dwords.begin())) continue;
                        match(static_cast<std::int32_t>(source));
                    }
                    if (index < job->userData.size()) {
                        const auto& user = job->userData[index];
                        for (std::size_t reg = 0; reg + 3u <= user.size(); ++reg) {
                            if (!std::equal(words, words + 3, user.begin() + static_cast<std::ptrdiff_t>(reg))) continue;
                            match(-10 - static_cast<std::int32_t>(reg));
                        }
                    }
                }
                if (found < 0 && found > -10 && (static_cast<std::size_t>(element) + 1u) * 4u <= binding.guestDescriptor.size()) {
                    const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
                    for (const auto& attribute : entry->programs[index]->vertexAttributes) {
                        if (!std::equal(words, words + 3, attribute.resource.fields.begin())) continue;
                        found = -3;
                        break;
                    }
                }
                if (found < 0 && found > -10 && found != -3) {
                    static std::atomic<int> shown{0};
                    if (shown.fetch_add(1) < 12) {
                        const auto* words = (static_cast<std::size_t>(element) + 1u) * 4u <= binding.guestDescriptor.size() ? binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u : nullptr;
                        std::fprintf(stderr, "[thin-template] unmatched buffer: stage %zu element %u found %d words %08x %08x %08x %08x; walker descriptors:", index, element, found, words ? words[0] : 0u, words ? words[1] : 0u, words ? words[2] : 0u, words ? words[3] : 0u);
                        if (job != nullptr && index < job->descriptors.size()) {
                            for (const auto& value : job->descriptors[index]) std::fprintf(stderr, " [%u: %08x %08x %08x %08x]", value.dwordCount, value.dwords[0], value.dwords[1], value.dwords[2], value.dwords[3]);
                        }
                        const auto locate = [&](const char* label, std::span<const std::uint32_t> pool) {
                            if (words == nullptr) return;
                            for (std::size_t at = 0; at + 3u <= pool.size(); ++at) {
                                if (std::equal(words, words + 3, pool.begin() + static_cast<std::ptrdiff_t>(at))) std::fprintf(stderr, " in %s at %zu", label, at);
                            }
                        };
                        locate("shader-data", entry->shaderData[index]);
                        if (index < flat.size()) locate("flat", flat[index]);
                        if (job != nullptr && index < job->flat.size()) locate("job-flat", job->flat[index]);
                        if (job != nullptr && index < job->shaderData.size()) locate("job-data", job->shaderData[index]);
                        if (job != nullptr && index < job->userData.size()) std::fprintf(stderr, " user words %zu", job->userData[index].size());
                        std::fprintf(stderr, " binding %u count %u stages %zu attributes %zu", binding.binding, binding.count, entry->stages.size(), entry->programs[index]->vertexAttributes.size());
                        std::fprintf(stderr, "\n");
                    }
                    return refuse(4);
                }
                std::uint32_t sourceWord3 = 0;
                std::uint32_t sourceFields = 0;
                if (found >= 0) {
                    const auto& value = job->descriptors[index][static_cast<std::size_t>(found)];
                    sourceWord3 = value.dwords[3];
                    sourceFields = ThinBufferFields(value.dwords.data());
                } else if (found <= -10) {
                    const auto reg = static_cast<std::size_t>(-10 - found);
                    const auto& user = job->userData[index];
                    if (reg + 3u >= user.size()) return refuse(4);
                    sourceWord3 = user[reg + 3u];
                    sourceFields = ThinBufferFields(user.data() + reg);
                }
                entry->bufferSources[index].push_back(found);
                entry->bufferSourceWord3[index].push_back(sourceWord3);
                entry->bufferSourceFields[index].push_back(sourceFields);
                entry->bufferWritten[index].push_back(element >= binding.bufferWritten.size() || binding.bufferWritten[element] ? 1u : 0u);
                entry->bufferWord3[index].push_back(binding.guestDescriptor[static_cast<std::size_t>(element) * 4u + 3u]);
                for (std::size_t word = 0; word < 3u; ++word) entry->bufferKept[index].push_back(binding.guestDescriptor[static_cast<std::size_t>(element) * 4u + word]);
            }
        }
    }
    entry->writes = drawWriteRanges(entry->state, entry->stages);
    Pm4::DrawParameters unindexed{};
    unindexed.indexed = false;
    entry->stageReads = QueuedDrawReadRanges(unindexed, entry->stages);
    const auto dropOnce = [](std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, std::pair<std::uint64_t, std::uint64_t> range) {
        if (const auto found = std::find(ranges.begin(), ranges.end(), range); found != ranges.end()) ranges.erase(found);
    };
    for (const auto& stage : entry->stages) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
        appendWrittenRanges(*stage.program, written);
        for (const auto& range : written) dropOnce(entry->writes, range);
        for (const auto& binding : stage.program->bindings) {
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers || binding.guestDescriptor.size() < static_cast<std::size_t>(binding.count) * 4u) continue;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
                const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1], words[2], words[3]}};
                dropOnce(entry->stageReads, {descriptor.Base48(), descriptor.Base48() + descriptor.GetSize()});
            }
        }
    }
    std::sort(entry->stageReads.begin(), entry->stageReads.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    for (const auto& range : entry->stageReads) {
        if (!merged.empty() && range.first <= merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
        else merged.push_back(range);
    }
    entry->stageReads = std::move(merged);
    RegisterThinEntry(key, std::move(entry));
}

}
