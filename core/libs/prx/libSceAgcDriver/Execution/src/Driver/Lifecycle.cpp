#include "prx/libSceAgcDriver/Execution/include/AsyncLog.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameRecorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/OpenXr.hpp"
#include "prx/libSceAgcDriver/Execution/include/WorkerSampler.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ParallelCompare.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestArenaDriverMemory.hpp"
#include "ShaderDiskCache.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <condition_variable>
#include <deque>
#include <exception>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sys/mman.h>
#endif
#ifdef __APPLE__
#include "prx/libSceAgcDriver/Execution/include/Driver/DriverMemory.hpp"
#endif

namespace AgcDriver::DriverDetail {

namespace {

constexpr std::uintptr_t InlineImportStackBytes = 256 * 1024;

std::atomic<std::uint64_t> gpuMapImportThreads{0};

void PrintFailure(std::exception_ptr error) {
    try {
        std::rethrow_exception(error);
    } catch (const std::exception& cause) {
        std::fprintf(stderr, "[gpu] driver failure: %s\n", cause.what());
    } catch (...) {
        std::fprintf(stderr, "[gpu] driver failure with a non-standard exception\n");
    }
    FlushAsyncLog_nid_no_patch();
    std::fflush(stderr);
}

#ifdef __APPLE__
constexpr std::uint64_t DriverMemoryAddress = MacOsDriverMemoryBase;
constexpr std::size_t DriverMemoryBytes = DriverMemorySpan;
constexpr std::uint64_t FsTableAddress = RetargetPs5DriverMemory(0xfe0040000ull);
#else
constexpr std::uint64_t DriverMemoryAddress = GuestArena::AgcDriverMemoryAddress;
constexpr std::size_t DriverMemoryBytes = GuestArena::AgcDriverMemoryBytes;
constexpr std::uint64_t FsTableAddress = DriverMemoryAddress + 0x40000ull;
#endif
constexpr std::uint64_t FsTableSlotBytes = 16u;
constexpr std::uint64_t FsTableSlots = 6u;
constexpr std::uint64_t FsRoutineRecords = 8u;
constexpr std::uint64_t FsRoutineRecordBytes = 16u;
constexpr std::uint64_t FsRoutineTableBytes = FsRoutineRecords * FsRoutineRecordBytes;
constexpr std::uint64_t FsRoutineTableAddress = FsTableAddress + FsTableSlots * FsTableSlotBytes;
constexpr std::uint64_t FsRoutineAddress = FsRoutineTableAddress + FsRoutineTableBytes;
constexpr std::uint32_t ScalarSetpcB64LinkS14 = 0xbe80200eu;
constexpr std::uint32_t ScalarEndProgram = 0xbf810000u;
constexpr std::uint64_t FsTableDword3 = 0x5204u;

void MapDriverMemory() {
    void* mapped;
#ifdef _WIN32
    mapped = reinterpret_cast<void*>(DriverMemoryAddress);
    GuestArena::GuestArenaCommit_nid_postfix(mapped, DriverMemoryBytes, PAGE_READWRITE, DriverMemoryBytes);
#elif defined(__APPLE__)
    mapped = mmap(reinterpret_cast<void*>(DriverMemoryAddress), DriverMemoryBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "map the AGC driver memory");
    if (reinterpret_cast<std::uint64_t>(mapped) != DriverMemoryAddress) munmap(mapped, DriverMemoryBytes);
#else
    mapped = mmap(reinterpret_cast<void*>(DriverMemoryAddress), DriverMemoryBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (mapped == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "map the AGC driver memory");
#endif
    if (reinterpret_cast<std::uint64_t>(mapped) != DriverMemoryAddress) throw std::runtime_error("the AGC driver memory was not mapped at its fixed address");
    auto* routineTable = reinterpret_cast<std::uint64_t*>(FsRoutineTableAddress);
    for (std::uint64_t record = 0; record < FsRoutineRecords; ++record) {
        routineTable[record * 2u] = FsRoutineAddress;
        routineTable[record * 2u + 1u] = 0u;
    }
    auto* routine = reinterpret_cast<std::uint32_t*>(FsRoutineAddress);
    routine[0] = ScalarSetpcB64LinkS14;
    routine[1] = ScalarEndProgram;
    auto* slot = reinterpret_cast<std::uint64_t*>(FsTableAddress);
    slot[0] = (FsRoutineTableAddress & 0xffffffffffffull) | 16ull << 48u;
    slot[1] = FsTableDword3 << 32u | FsRoutineRecords;
#ifndef _WIN32
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapped, DriverMemoryBytes);
#endif
    GuestAllocations::Mutation mutation;
    mutation.Add(mapped, DriverMemoryBytes, true, true, true);
}

bool StackHoldsImport() {
#ifdef _WIN32
    ULONG_PTR low = 0;
    ULONG_PTR high = 0;
    GetCurrentThreadStackLimits(&low, &high);
#else
    struct Bounds {
        std::uintptr_t low = 0;
        std::uintptr_t high = 0;
        Bounds() {
#ifdef __APPLE__
            const auto self = pthread_self();
            high = reinterpret_cast<std::uintptr_t>(pthread_get_stackaddr_np(self));
            low = high - pthread_get_stacksize_np(self);
#else
            pthread_attr_t attributes;
            if (pthread_getattr_np(pthread_self(), &attributes) != 0) return;
            void* base = nullptr;
            std::size_t size = 0;
            if (pthread_attr_getstack(&attributes, &base, &size) == 0 && base != nullptr) {
                low = reinterpret_cast<std::uintptr_t>(base);
                high = low + size;
            }
            pthread_attr_destroy(&attributes);
#endif
        }
    };
    thread_local const Bounds bounds;
    const auto low = bounds.low;
    const auto high = bounds.high;
#endif
    const auto frame = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
    return frame >= low && frame < high && frame - low >= InlineImportStackBytes;
}

#ifdef _WIN32
struct MapImport {
    GuestAllocations::Mapped ranges;
    std::uint64_t generation = 0;
    bool join = false;
    std::uint64_t key = 0;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    bool straddling = false;
};

struct MapImportWorker {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<MapImport> queue;
    std::thread thread;
    bool busy = false;
    bool stopping = false;
    std::shared_ptr<VulkanDevice> (*device)() = nullptr;
    std::atomic<std::uint64_t> queued{0};
    std::atomic<std::uint64_t> imported{0};
    std::atomic<std::uint64_t> underLock{0};
    std::atomic<std::uint64_t> skipped{0};
};

MapImportWorker& mapImports() {
    static auto* const worker = new MapImportWorker();
    return *worker;
}

void importMapped(MapImportWorker& worker, const MapImport& entry) {
    const auto begin = std::chrono::steady_clock::now();
    bool locked = false;
    try {
        const auto current = worker.device();
        if (current == nullptr || std::all_of(entry.ranges.begin(), entry.ranges.end(), [](const auto& range) { return range.expired(); })) {
            worker.skipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (!current->ImportGuestMemory(entry.ranges, entry.generation, false, true)) {
            locked = true;
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            if (worker.device() != current) {
                worker.skipped.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            current->ImportGuestMemory(entry.ranges, entry.generation, true, true);
            worker.underLock.fetch_add(1, std::memory_order_relaxed);
        }
        worker.imported.fetch_add(1, std::memory_order_relaxed);
    } catch (const std::exception& error) {
        worker.skipped.fetch_add(1, std::memory_order_relaxed);
        std::fprintf(stderr, "[gpu] import of GPU memory at its mapping failed: %s\n", error.what());
    }
    if (auto* trace = PerformanceTrace::Recording() ? PerformanceTrace::Thread() : nullptr) trace->Add("MapImport", locked ? "locked" : "unlocked", begin, std::chrono::steady_clock::now());
}

void prepareJoin(MapImportWorker& worker, const MapImport& entry) {
    const auto begin = std::chrono::steady_clock::now();
    auto prepared = begin;
    std::uint64_t base = 0;
    bool published = false;
    try {
        const auto current = worker.device();
        if (current == nullptr) return;
        base = current->PrepareJoinedImport(entry.key, entry.begin, entry.end, entry.straddling);
        prepared = std::chrono::steady_clock::now();
        if (base != 0) {
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            if (worker.device() == current) published = current->PublishJoinedImport(base);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[gpu] join of host imports on the map import thread failed: %s\n", error.what());
    }
    if (auto* trace = PerformanceTrace::Recording() ? PerformanceTrace::Thread() : nullptr) {
        trace->Add("MapImport", base != 0 ? "join prepared" : "join declined", begin, prepared);
        if (base != 0) trace->Add("MapImport", published ? "join published" : "join dropped", prepared, std::chrono::steady_clock::now());
    }
}

void runMapImports() {
    if (PerformanceTrace::Configured()) PerformanceTrace::BindThread("map import", TraceThread::DefaultCapacity / 8);
    auto& worker = mapImports();
    std::unique_lock lock(worker.mutex);
    for (;;) {
        worker.changed.wait(lock, [&] { return worker.stopping || !worker.queue.empty(); });
        if (worker.stopping) return;
        const auto entry = std::move(worker.queue.front());
        worker.queue.pop_front();
        worker.busy = true;
        lock.unlock();
        if (entry.join) prepareJoin(worker, entry);
        else importMapped(worker, entry);
        lock.lock();
        worker.busy = false;
        worker.changed.notify_all();
    }
}

bool queueMapImport(MapImport entry) {
    auto& worker = mapImports();
    {
        std::lock_guard lock(worker.mutex);
        if (worker.stopping) return !entry.join;
        if (!worker.thread.joinable()) {
            try {
                worker.thread = Libc::StartHostThread(runMapImports);
            } catch (const std::system_error& error) {
                std::fprintf(stderr, "[gpu] no thread for the imports of GPU mappings, importing on the mapping thread: %s\n", error.what());
                return false;
            }
        }
        if (!entry.join) worker.queued.fetch_add(1, std::memory_order_relaxed);
        worker.queue.push_back(std::move(entry));
    }
    worker.changed.notify_all();
    return true;
}

bool queueJoin(std::uint64_t key, std::uint64_t begin, std::uint64_t end, bool straddling) {
    if (Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoMapImportThread)) return false;
    MapImport entry;
    entry.join = true;
    entry.key = key;
    entry.begin = begin;
    entry.end = end;
    entry.straddling = straddling;
    return queueMapImport(std::move(entry));
}

void stopMapImports() {
    require(!GuestMemory::GpuMutex().HeldByThisThread(), "the map import thread cannot be stopped under the GPU lock");
    Graphics::SetJoinPreparer(nullptr);
    auto& worker = mapImports();
    std::thread thread;
    {
        std::lock_guard lock(worker.mutex);
        worker.stopping = true;
        worker.skipped.fetch_add(static_cast<std::uint64_t>(std::count_if(worker.queue.begin(), worker.queue.end(), [](const MapImport& entry) { return !entry.join; })), std::memory_order_relaxed);
        worker.queue.clear();
        thread = std::move(worker.thread);
    }
    worker.changed.notify_all();
    if (thread.joinable()) thread.join();
    Graphics::ForgetJoinRequests();
    const auto queued = worker.queued.load(std::memory_order_relaxed);
    if (queued != 0) std::fprintf(stderr, "[gpu] imports of GPU mappings on the map import thread: queued %llu, imported %llu (%llu under the GPU lock), skipped %llu\n", static_cast<unsigned long long>(queued), static_cast<unsigned long long>(worker.imported.load(std::memory_order_relaxed)), static_cast<unsigned long long>(worker.underLock.load(std::memory_order_relaxed)), static_cast<unsigned long long>(worker.skipped.load(std::memory_order_relaxed)));
}
#endif

}

std::uint64_t Driver::GpuMapImportThreads() {
    return gpuMapImportThreads.load(std::memory_order_relaxed);
}

void Driver::DrainMapImports() {
#ifdef _WIN32
    require(!GuestMemory::GpuMutex().HeldByThisThread(), "the map imports cannot be drained under the GPU lock");
    auto& worker = mapImports();
    std::unique_lock lock(worker.mutex);
    worker.changed.wait(lock, [&] { return worker.stopping || (worker.queue.empty() && !worker.busy); });
#endif
}

MapImportCounts Driver::MapImportCounters() {
#ifdef _WIN32
    const auto& worker = mapImports();
    return {worker.queued.load(std::memory_order_relaxed), worker.imported.load(std::memory_order_relaxed), worker.underLock.load(std::memory_order_relaxed), worker.skipped.load(std::memory_order_relaxed)};
#else
    return {};
#endif
}

Driver& Driver::Get() {
    static Driver driver;
    return driver;
}

Driver::~Driver() {
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    GuestAllocations::GuestAllocationsSetGpuMapObserver_nid_postfix(nullptr);
    stop();
}

void Driver::Shutdown() {
    stop();
    raiseIndirectFault();
    std::lock_guard lock(mutex);
    rethrowFailure();
}

#ifdef APS5_PROFILE_GENERATE
extern "C" void __gcov_dump(void);
extern "C" void __gcov_reset(void);

namespace {

struct ProfileDumps {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread thread;
    bool stopping = false;
};

ProfileDumps& profileDumps() {
    static auto* const dumps = new ProfileDumps();
    return *dumps;
}

void dumpProfile() {
    __gcov_dump();
    __gcov_reset();
}

void startProfileDumps() {
    auto& dumps = profileDumps();
    std::lock_guard lock(dumps.mutex);
    if (dumps.stopping || dumps.thread.joinable()) return;
    dumps.thread = std::thread([&dumps] {
        std::unique_lock wait(dumps.mutex);
        while (!dumps.wake.wait_for(wait, std::chrono::seconds(20), [&] { return dumps.stopping; })) dumpProfile();
    });
}

void stopProfileDumps() {
    auto& dumps = profileDumps();
    {
        std::lock_guard lock(dumps.mutex);
        if (dumps.stopping) return;
        dumps.stopping = true;
    }
    dumps.wake.notify_one();
    if (dumps.thread.joinable()) dumps.thread.join();
    dumpProfile();
}

}
#else
namespace {

void startProfileDumps() {}

void stopProfileDumps() {}

}
#endif

void Driver::stop() {
    require(!onWorkerThread(), "worker cannot stop itself");
    std::lock_guard shutdownLock(shutdownMutex);
    if (stopped) return;
    OpenXr::Shutdown();
    stopQueueCensus();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    if (!GuestMemory::StopHostWrites(1000)) std::fprintf(stderr, "[driver] a host write was still inside the driver's hook 1 s into the shutdown; stopping without waiting for it\n");
    LibcRequestShutdown_nid_postfix();
    {
        std::lock_guard lock(mutex);
        stopping = true;
        MarkPreparationClosed();
        eopFlips.clear();
        for (auto& [queue, worker] : workers) {
            worker.pending.clear();
            worker.unfinishedWrites.clear();
            worker.queued.store(0, std::memory_order_release);
        }
    }
    changed.notify_all();
    for (auto& [queue, worker] : workers) {
        if (worker.thread.joinable()) worker.thread.join();
    }
    try {
        DrawFinisher::Get().Drain();
    } catch (...) {
    }
    DrawPipeline::Queue0().Stop();
    DrawPipeline::Queue0().ReleaseRetired();
    DrawFinisher::Get().ReleaseRan();
    StopWorkerSampler();
    CloseRegistrationPreparation();
    Graphics::StopPipelineLibraryWorker();
#ifdef _WIN32
    stopMapImports();
#endif
    std::lock_guard gpuLock(GuestMemory::GpuMutex());
    Graphics::ReportHostImports();
    device.Reset();
    replacedDevices.clear();
    Graphics::FlushPipelineJournal();
    Graphics::ShutdownGuestBufferWorkers();
    Graphics::StopCompareHelpers();
    ShaderRecompiler::ShaderDiskCache::Shutdown();
    PerformanceTrace::StopOutput();
    FlushAsyncLogAtEnd_nid_no_patch();
    StopProfileOutput_nid_no_patch();
    CaptureTrace::Stop();
    stopProfileDumps();
    stopped = true;
}

Driver::Driver() {
    startProfileDumps();
    InstallAsyncLog_nid_no_patch();
    static const bool driverMemory = (MapDriverMemory(), true);
    static_cast<void>(driverMemory);
    LibcSetExitDrain_nid_no_patch([] {
        const auto current = Driver::Get().device.Load();
        if (current) current->SavePipelineCache();
    });
    static_cast<void>(GuestMemory::TrackerGeneration());
    ShaderMemory::SetWaitedMsProvider(&Graphics::Recorder::ThreadWaitedMs);
    GuestMemory::SetWaitedMsProvider(&Graphics::Recorder::ThreadWaitedMs);
    try {
        LibcRegisterShutdown_nid_postfix([] { Driver::Get().Shutdown(); });
    } catch (...) {
        stop();
        throw;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&GuestMemory::PrepareHostWrite);
    GuestArena::GuestArenaSetArmGate_nid_no_patch([] { return Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::ArmBlocks); });
#ifdef _WIN32
    mapImports().device = [] { return Driver::Get().device.Load(); };
    Graphics::SetJoinPreparer(&queueJoin);
#endif
    GuestAllocations::GuestAllocationsSetGpuMapObserver_nid_postfix([](const GuestAllocations::Mapped& ranges, std::uint64_t generation) {
#ifdef _WIN32
        if (!Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoMapImportThread) && (Driver::Get().device.Load() == nullptr || queueMapImport({ranges, generation}))) return;
#endif
        const auto import = [&] {
            try {
                const auto current = Driver::Get().device.Load();
                if (current == nullptr || current->ImportGuestMemory(ranges, generation, false)) return;
                std::unique_lock lock(GuestMemory::GpuMutex(), std::try_to_lock);
                if (!lock.owns_lock()) return;
                if (Driver::Get().device.Load() == current) current->ImportGuestMemory(ranges, generation, true);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "[gpu] import of GPU memory at its mapping failed: %s\n", error.what());
            }
        };
        if (GuestMemory::GpuMutex().HeldByThisThread() || StackHoldsImport()) {
            import();
            return;
        }
        std::thread host;
        try {
            host = Libc::StartHostThread(import);
        } catch (const std::system_error& error) {
            std::fprintf(stderr, "[gpu] import of GPU memory at its mapping failed: no host thread to run it on: %s\n", error.what());
            return;
        }
        gpuMapImportThreads.fetch_add(1, std::memory_order_relaxed);
        host.join();
    });
    PerformanceOverlay::SetDriverCounters([] { return Driver::Get().OverlayCounters(); });
}

void Driver::WaitIdle() {
    require(!onWorkerThread(), "worker cannot wait for itself");
    {
        std::unique_lock lock(mutex);
        const auto target = accepted;
        ++idleWaiters;
        changed.wait(lock, [&] { return failure != nullptr || stopping || completed >= target; });
        --idleWaiters;
        rethrowFailure();
        checkStopping();
    }
    waitVulkanIdle();
}

void Driver::WaitForVideoOutReopen(std::uint32_t handle, std::uint64_t address, std::size_t bytes) {
    require(!onWorkerThread(), "worker cannot wait for itself");
    {
        std::unique_lock lock(mutex);
        const auto target = accepted;
        const auto exempt = [&](std::uint64_t serial, const ReopenExemption& exemption) {
            if (serial > target || exemption.flipHandle == handle) return false;
            const auto other = exemption.address;
            return exemption.bytes == 0 || (other < address ? address - other >= exemption.bytes : other - address >= bytes);
        };
        ++idleWaiters;
        changed.wait(lock, [&] {
            if (failure != nullptr || stopping || completed >= target) return true;
            const auto finished = std::distance(completedOutOfOrder.begin(), completedOutOfOrder.upper_bound(target));
            auto pending = target - completed - static_cast<std::uint64_t>(finished);
            for (const auto& [serial, exemption] : reopenExemptions) {
                if (exempt(serial, exemption)) --pending;
            }
            return pending == 0;
        });
        --idleWaiters;
        for (auto& [serial, exemption] : reopenExemptions) exemption.passed = exemption.passed || exempt(serial, exemption);
        rethrowFailure();
        checkStopping();
    }
    waitVulkanIdle();
}

void Driver::waitVulkanIdle() {
    std::exception_ptr waitFailure;
    {
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (const auto localDevice = device.Load()) {
            try {
                localDevice->WaitIdle();
            } catch (...) {
                waitFailure = std::current_exception();
            }
        }
    }
    if (waitFailure != nullptr) {
        ReportFailure(waitFailure);
        std::rethrow_exception(waitFailure);
    }
    raiseIndirectFault();
    std::lock_guard lock(mutex);
    rethrowFailure();
}

void Driver::WaitDeviceIdle() {
    if (const auto localDevice = device.Load()) localDevice->WaitIdle();
}

bool Driver::WaitIdleFor(std::chrono::milliseconds timeout) {
    require(!onWorkerThread(), "worker cannot wait for itself");
    std::unique_lock lock(mutex);
    const auto target = accepted;
    ++idleWaiters;
    const bool idle = changed.wait_for(lock, timeout, [&] { return failure != nullptr || stopping || completed >= target; });
    --idleWaiters;
    rethrowFailure();
    checkStopping();
    return idle;
}

bool Driver::WaitIdleUnlessTitleWaitsFor(std::chrono::milliseconds timeout) {
    require(!onWorkerThread(), "worker cannot wait for itself");
    std::unique_lock lock(mutex);
    const auto target = accepted;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    const auto idle = [&] { return failure != nullptr || stopping || completed >= target; };
    const auto titleWaits = [&] {
        return std::any_of(awaitedSlots.begin(), awaitedSlots.end(), [&](const AwaitedSlot& slot) {
            const auto awaited = slot.address.load(std::memory_order_acquire);
            return awaited != 0 && awaitsTitle(awaited);
        });
    };
    ++idleWaiters;
    while (!idle() && !titleWaits() && std::chrono::steady_clock::now() < deadline) changed.wait_for(lock, std::chrono::milliseconds(1));
    --idleWaiters;
    rethrowFailure();
    checkStopping();
    return idle();
}

bool Driver::WaitSubmissionPacedFor(std::chrono::milliseconds timeout) {
    return WaitSubmissionPacedFor(timeout, false);
}

bool Driver::WaitSubmissionPacedFor(std::chrono::milliseconds timeout, bool allowGraphicsLabelWait) {
    require(!onWorkerThread(), "worker cannot wait for itself");
    std::unique_lock lock(mutex);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    const auto paced = [&] {
        if (failure != nullptr || stopping) return true;
        if (submissionPaced()) return true;
        if (!allowGraphicsLabelWait) return false;
        const auto& graphicsWait = awaitedSlots[0];
        const auto fields = blockedOn(graphicsWait, 0);
        return fields && (fields->shape >> 32u) == 4 && parkedOnTitle() && awaitedUnchanged(graphicsWait, *fields);
    };
    ++idleWaiters;
    bool done = paced();
    while (!done && std::chrono::steady_clock::now() < deadline) done = changed.wait_for(lock, std::chrono::milliseconds(1), paced);
    --idleWaiters;
    rethrowFailure();
    checkStopping();
    return done;
}

bool Driver::WaitSettledFor(std::chrono::milliseconds timeout) {
    require(!onWorkerThread(), "worker cannot wait for itself");
    std::unique_lock lock(mutex);
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    const auto settled = [&] {
        if (failure != nullptr || stopping) return true;
        captureHold.store(true, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (completed >= accepted || parkedOnTitle()) return true;
        captureHold.store(false, std::memory_order_relaxed);
        return false;
    };
    ++idleWaiters;
    bool done = settled();
    while (!done && std::chrono::steady_clock::now() < deadline) done = changed.wait_for(lock, std::chrono::milliseconds(1), settled);
    --idleWaiters;
    rethrowFailure();
    checkStopping();
    return done;
}

bool Driver::WaitSettledAtReleasedRewindFor(std::uint32_t queue, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        {
            std::lock_guard lock(mutex);
            rethrowFailure();
            checkStopping();
            captureHold.store(true, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_seq_cst);
            if (parkedOnTitle(queue)) return true;
            captureHold.store(false, std::memory_order_relaxed);
        }
        if (std::chrono::steady_clock::now() >= deadline) return false;
        if (queue == 0 && completionsPending()) reapCompletionLabels();
        PollSleep();
    }
}

bool Driver::SettledHeld() {
    std::lock_guard lock(mutex);
    return captureHold.load(std::memory_order_relaxed);
}

bool Driver::Settled() {
    std::lock_guard lock(mutex);
    return failure != nullptr || stopping || completed >= accepted || parkedOnTitle();
}

AgcDriver::UnsettledState Driver::Unsettled() {
    AgcDriver::UnsettledState state;
    {
        std::lock_guard lock(mutex);
        state.uncommittedQueue0 = queue0Uncommitted.size();
        state.runningWorkers = runningWorkers.load(std::memory_order_acquire);
        state.orderHolders = orderHolders.load(std::memory_order_acquire);
        state.drawPipelineBusy = DrawPipeline::Queue0().Busy();
        state.drawFinisherBusy = DrawFinisher::Busy();
        state.queuedLabelsPending = Graphics::Recorder::QueuedLabelsPending();
        state.completionsPending = completionsPending();
        for (const auto& [queue, worker] : workers) {
            if (awaitedSlots[queue == 0 ? 0 : queue - 0x20 + 1].address.load(std::memory_order_acquire) != 0) continue;
            if (!worker.executing && worker.pending.empty()) continue;
            if (state.runningCount == state.running.size()) break;
            auto& running = state.running[state.runningCount++];
            running.queue = queue;
            running.pending = worker.pending.size();
            const auto packet = worker.executing ? worker.executingPacket.load(std::memory_order_acquire) : 0;
            if (packet == 0) continue;
            running.executing = true;
            running.dword = (packet >> 8u) - 1u;
            running.opcode = static_cast<std::uint32_t>(packet & 0xffu);
            const auto name = Pm4::KnownName((3u << 30u) | (running.opcode << 8u));
            const auto length = std::min(name.size(), running.packet.size() - 1);
            std::copy_n(name.data(), length, running.packet.data());
        }
    }
    if (const auto localDevice = device.Load()) {
        const auto now = std::chrono::steady_clock::now();
        for (const auto& build : localDevice->ComputeBuildsInFlight()) {
            if (state.buildCount == state.builds.size()) break;
            const auto elapsed = build.started == std::chrono::steady_clock::time_point{} ? 0 : std::chrono::duration_cast<std::chrono::milliseconds>(now - build.started).count();
            state.builds[state.buildCount++] = {build.program, build.words, static_cast<std::uint64_t>(std::max<std::int64_t>(elapsed, 0)), build.ahead};
        }
    }
    return state;
}

void Driver::ReleaseSettled() {
    if (!captureHold.load(std::memory_order_relaxed)) return;
    {
        std::lock_guard lock(mutex);
        captureHold.store(false, std::memory_order_relaxed);
    }
    changed.notify_all();
}

std::vector<AwaitedWait> Driver::AwaitedWaits() {
    std::vector<AwaitedWait> result;
    for (const auto& slot : awaitedSlots) {
        const auto fields = readAwaited(slot, 0);
        if (!fields) continue;
        AwaitedWait wait;
        wait.address = fields->address;
        wait.reference = fields->reference;
        wait.mask = fields->mask;
        wait.function = static_cast<std::uint32_t>(fields->shape);
        wait.bytes = static_cast<std::uint32_t>(fields->shape >> 32u);
        if (awaitedUnchanged(slot, *fields)) result.push_back(wait);
    }
    return result;
}

void Driver::WaitForPipelineJournal() {
    std::shared_ptr<VulkanDevice> localDevice = device.Load();
    if (localDevice == nullptr) {
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (device == nullptr) device = std::make_shared<VulkanDevice>();
        localDevice = device;
    }
    localDevice->WaitForPipelineJournalReplay();
}

void Driver::ResetReplayQueueState() {
    std::lock_guard lock(mutex);
    require(completed == accepted, "cannot reset replay queue state with submissions in flight");
    queues.clear();
    resetGraphics = false;
}

void Driver::SetPacketObserver(IPacketObserver* observer) {
    packetObserver.store(observer, std::memory_order_release);
}

void Driver::FinishObservedWork(std::uint32_t queue) {
    require(onWorkerThread(), "observed work is finished on the worker of its queue");
    require(DrawPipeline::Depth() == 0, "observed work finishes on its queue's worker only with APS5_PIPELINED_DRAWS=0");
    {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        recordDeferredLabels(device.Load().get(), queue);
    }
    waitVulkanIdle();
}

std::pair<std::uint64_t, std::uint64_t> Driver::SerialProgress() {
    std::lock_guard lock(mutex);
    return {accepted, completed};
}

void Driver::raiseIndirectFault() {
    const auto fault = Graphics::Recorder::IndirectFault();
    if (fault.empty()) return;
    ReportFailure(std::make_exception_ptr(std::runtime_error(fault)));
    static_cast<void>(Graphics::Recorder::TakeIndirectFault());
}

std::pair<std::uint64_t, std::uint64_t> Driver::WorkProgress() {
    std::lock_guard lock(mutex);
    return {completed + completedOutOfOrder.size(), packetsDone.load(std::memory_order_relaxed)};
}

void Driver::CheckFailure() {
    raiseIndirectFault();
    if (failed.load(std::memory_order_acquire)) {
        std::lock_guard lock(mutex);
        rethrowFailure();
    }
    checkStopping();
}

void Driver::ReportFailure(std::exception_ptr error) {
    require(error != nullptr, "null asynchronous failure");
    bool first = false;
    {
        std::lock_guard lock(mutex);
        first = !failure;
        if (first) failure = error;
        failed.store(true, std::memory_order_release);
        {
            std::lock_guard tails(tailsMutex);
            unreadTails.clear();
        }
        for (const auto& [handle, output] : outputs) output->Fail(failure);
        for (auto& [queue, worker] : workers) {
            for (const auto& item : worker.pending) {
                for (const auto& [offset, flip] : item.flips) flip->Fail(failure);
            }
            worker.pending.clear();
            worker.unfinishedWrites.clear();
            worker.queued.store(0, std::memory_order_release);
        }
        if (first) PrintFailure(error);
    }
    changed.notify_all();
    if (first) FrameRecorder::ReportCaptureFailure(error);
}

bool Driver::Failed() const {
    return failed.load(std::memory_order_acquire);
}

void Driver::rethrowFailure() const {
    if (failure != nullptr) {
        std::rethrow_exception(failure);
    }
}

void Driver::checkStopping() const {
    if (stopping.load(std::memory_order_acquire) || shutdownToken.stop_requested()) throw ProcessShutdown{};
}

bool& Driver::onWorkerThread() {
    static thread_local bool worker = false;
    return worker;
}

}

namespace AgcDriver {

void FlushAsyncLog_nid_no_patch() {
    AsyncLog::Get().Flush();
}

std::unique_lock<std::mutex> HoldAsyncLog() {
    return AsyncLog::Get().Hold();
}

}

extern "C" void* AgcDriverStaticTable_nid_postfix() {
    static_cast<void>(AgcDriver::DriverDetail::Driver::Get());
    return reinterpret_cast<void*>(AgcDriver::DriverDetail::FsTableAddress);
}
