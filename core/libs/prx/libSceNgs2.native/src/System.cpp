#include "prx/libSceNgs2.native/tests/Ngs2Test.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "prx/libc/include/General.hpp"
#include "prx/libSceNgs2/include/Api.hpp"
#include "Ngs2Internal.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"

#ifdef APS5_NGS2_PS4_LIBRARY
static constexpr bool PS4_LIBRARY = true;
#else
static constexpr bool PS4_LIBRARY = false;
#endif

using Ngs2ParseReadHandler = std::int32_t (APS5_VABI *)(std::uintptr_t user_data, std::uint32_t offset, void* data, std::size_t size);

static std::vector<Ngs2System*>& Systems() {
    static auto* const systems = new std::vector<Ngs2System*>();
    return *systems;
}

struct Ngs2ReportRegistration {
    std::uint32_t type;
    Ngs2ReportHandler handler;
    std::uintptr_t userData;
};

static std::vector<Ngs2ReportRegistration*>& ReportRegistrations() {
    static auto* const registrations = new std::vector<Ngs2ReportRegistration*>();
    return *registrations;
}

std::string Ngs2Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%x", value);
    return text;
}

std::recursive_mutex& Ngs2Mutex() {
    static auto* const mutex = new std::recursive_mutex();
    return *mutex;
}

static std::uint32_t& LockDepth() {
    thread_local std::uint32_t depth = 0;
    return depth;
}

static TimedWait::Condition& Ngs2Waiters() {
    static auto* const waiters = new TimedWait::Condition();
    return *waiters;
}

Ngs2Lock::Ngs2Lock() {
    Ngs2Mutex().lock();
    ++LockDepth();
}

Ngs2Lock::~Ngs2Lock() {
    --LockDepth();
    Ngs2Mutex().unlock();
}

Ngs2Unlocked::Ngs2Unlocked() : depth(std::exchange(LockDepth(), 0u)) {
    for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().unlock();
}

Ngs2Unlocked::~Ngs2Unlocked() {
    for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().lock();
    LockDepth() = depth;
}

struct HeldNgs2Lock {
    std::uint32_t depth = 0;

    void unlock() {
        depth = std::exchange(LockDepth(), 0u);
        for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().unlock();
    }

    void lock() {
        for (std::uint32_t i = 0; i < depth; ++i) Ngs2Mutex().lock();
        LockDepth() = depth;
    }
};

struct ExclusiveState {
    std::thread::id owner;
    std::uint32_t depth = 0;
};

static ExclusiveState& Exclusive() {
    static ExclusiveState state;
    return state;
}

bool Ngs2RenderingHere(const Ngs2System& system) {
    return system.renderDepth != 0;
}

static thread_local bool jobWorker = false;

bool Ngs2SetJobWorker(bool active) {
    return std::exchange(jobWorker, active);
}

bool Ngs2ExclusiveElsewhere() {
    if (jobWorker) return false;
    return Exclusive().depth != 0 && Exclusive().owner != std::this_thread::get_id();
}

void Ngs2EnterExclusive() {
    if (jobWorker) throw std::runtime_error("NGS2: exclusive locking from a render job is not implemented");
    Exclusive().owner = std::this_thread::get_id();
    ++Exclusive().depth;
}

void Ngs2LeaveExclusive(std::uint32_t depth) {
    Exclusive().depth -= depth;
    if (Exclusive().depth != 0) return;
    Exclusive().owner = {};
    Ngs2NotifyWaiters();
}

void Ngs2WaitOnce() {
    HeldNgs2Lock held;
    Ngs2Waiters().Wait(held);
}

void Ngs2NotifyWaiters() {
    Ngs2Waiters().NotifyAll();
}

struct SystemLockState {
    std::thread::id owner;
    std::uint32_t depth = 0;
};

static std::mutex& SystemLockMutex() {
    static auto* const mutex = new std::mutex();
    return *mutex;
}

static TimedWait::Condition& SystemLockReleased() {
    static auto* const released = new TimedWait::Condition();
    return *released;
}

static std::map<Ngs2Handle, SystemLockState>& SystemLocks() {
    static auto* const locks = new std::map<Ngs2Handle, SystemLockState>();
    return *locks;
}

static void ReleaseSystemLock(SystemLockState& state) {
    if (state.depth == 0) return;
    if (--state.depth == 0) {
        state.owner = {};
        SystemLockReleased().NotifyAll();
    }
}

Ngs2System* Ngs2FindSystem(Ngs2Handle handle) {
    auto& systems = Systems();
    const auto found = std::find(systems.begin(), systems.end(), reinterpret_cast<Ngs2System*>(handle));
    return found == systems.end() || (*found)->destroying ? nullptr : *found;
}

std::vector<Ngs2DetachedRack>& Ngs2DetachedRacks() {
    static auto* const racks = new std::vector<Ngs2DetachedRack>();
    return *racks;
}

Ngs2Rack* Ngs2FindRack(Ngs2Handle handle) {
    for (const auto& detached : Ngs2DetachedRacks())
        if (reinterpret_cast<Ngs2Handle>(detached.rack) == handle) return detached.rack;
    for (auto* system : Systems()) {
        if (system->destroying) continue;
        for (auto* rack : system->racks) {
            if (!rack->destroying && reinterpret_cast<Ngs2Handle>(rack) == handle) return rack;
        }
    }
    return nullptr;
}

Ngs2Voice* Ngs2FindVoice(Ngs2Handle handle) {
    for (const auto& detached : Ngs2DetachedRacks())
        for (auto& voice : detached.voices)
            if (reinterpret_cast<Ngs2Handle>(&voice) == handle) return &voice;
    for (auto* system : Systems()) {
        if (system->destroying) continue;
        for (auto* rack : system->racks) {
            if (rack->destroying) continue;
            for (auto& voice : rack->voices) {
                if (reinterpret_cast<Ngs2Handle>(&voice) == handle) return &voice;
            }
        }
    }
    return nullptr;
}

Ngs2Stream* Ngs2FindStream(Ngs2Handle handle) {
    for (auto* system : Systems()) {
        if (system->destroying) continue;
        for (auto* stream : system->streams) {
            if (!stream->destroying && reinterpret_cast<Ngs2Handle>(stream) == handle) return stream;
        }
    }
    return nullptr;
}

void* Ngs2Place(const Ngs2ContextBufferInfo* bufferInfo, std::size_t size, std::size_t alignment) {
    if (bufferInfo == nullptr || bufferInfo->host_buffer == nullptr || bufferInfo->host_buffer_size < size) {
        throw std::invalid_argument("NGS2: the context buffer is missing or smaller than the queried size");
    }
    if (reinterpret_cast<std::uintptr_t>(bufferInfo->host_buffer) % alignment != 0) {
        throw std::invalid_argument("NGS2: the context buffer is not aligned to " + std::to_string(alignment) + " bytes");
    }
    const auto first = reinterpret_cast<std::uintptr_t>(bufferInfo->host_buffer);
    const Ngs2Lock lock;
    std::erase_if(Ngs2DetachedRacks(), [&](const Ngs2DetachedRack& detached) {
        const auto rack = reinterpret_cast<std::uintptr_t>(detached.rack);
        return rack < first + size && first < rack + sizeof(Ngs2Rack);
    });
    return bufferInfo->host_buffer;
}

int Ngs2ReleaseBuffer(const Ngs2BufferAllocator& allocator, Ngs2ContextBufferInfo bufferInfo, Ngs2ContextBufferInfo* outBufferInfo) {
    if (outBufferInfo != nullptr) {
        const Ngs2ContextBufferInfo value = allocator.free_handler == nullptr ? bufferInfo : Ngs2ContextBufferInfo{};
        if (!WriteGuest(outBufferInfo, value)) GuestFault_nid_no_patch(__func__);
    }
    return allocator.free_handler == nullptr ? SCE_NGS2_OK : allocator.free_handler(&bufferInfo);
}

static int Allocate(const Ngs2BufferAllocator* allocator, std::size_t size, Ngs2ContextBufferInfo& bufferInfo) {
    if (allocator->free_handler == nullptr) APS5_INVALID_ARG_EX;
    bufferInfo.host_buffer_size = size;
    bufferInfo.user_data = allocator->user_data;
    const int result = allocator->alloc_handler(&bufferInfo);
    if (result < 0) return result;
    if (result != SCE_NGS2_OK) throw std::runtime_error("NGS2: the allocator handler failed with " + std::to_string(result));
    return SCE_NGS2_OK;
}

static Ngs2SystemOption DefaultSystemOption() {
    Ngs2SystemOption option{};
    option.size = sizeof(Ngs2SystemOption);
    option.max_grain_samples = 512;
    option.num_grain_samples = 256;
    option.sample_rate = 48000;
    option.max_voice_channels = 8;
    return option;
}

static constexpr std::uint32_t MAX_GRAIN_SAMPLES = 2048;
static constexpr std::uint32_t MAX_VOICE_CHANNELS = 37;

static bool ValidGrainSamples(std::uint32_t grainSamples, std::uint32_t maxSamples) {
    return grainSamples >= MIN_GRAIN_SAMPLES && grainSamples <= maxSamples && grainSamples % MIN_GRAIN_SAMPLES == 0;
}

static bool ValidSampleRate(std::uint32_t sampleRate) {
    static constexpr std::uint32_t rates[] = {11025, 12000, 22050, 24000, 44100, 48000, 88200, 96000, 176400, 192000};
    return std::find(std::begin(rates), std::end(rates), sampleRate) != std::end(rates);
}

static int CheckSystemOption(const Ngs2SystemOption* option, Ngs2SystemOption& checked) {
    if (option == nullptr) {
        checked = DefaultSystemOption();
        return SCE_NGS2_OK;
    }
    Ngs2SystemOption localOption{};
    if (!ReadGuest(option, localOption)) GuestFault_nid_no_patch(__func__);
    if (localOption.size != sizeof(Ngs2SystemOption)) return SCE_NGS2_ERROR_INVALID_OPTION_SIZE;
    constexpr std::uint32_t knownFlags = 0x2;
    if ((localOption.flags & ~knownFlags) != 0) throw std::runtime_error("NGS2: system option flags " + Ngs2Hex(localOption.flags) + " are not implemented");
    if (!ValidGrainSamples(localOption.max_grain_samples, MAX_GRAIN_SAMPLES)) return SCE_NGS2_ERROR_INVALID_MAX_GRAIN_SAMPLES;
    if (!ValidGrainSamples(localOption.num_grain_samples, localOption.max_grain_samples)) return SCE_NGS2_ERROR_INVALID_NUM_GRAIN_SAMPLES;
    if (!ValidSampleRate(localOption.sample_rate)) return SCE_NGS2_ERROR_INVALID_SAMPLE_RATE;
    if (localOption.max_voice_channels < 1 || localOption.max_voice_channels > MAX_VOICE_CHANNELS) return SCE_NGS2_ERROR_INVALID_NUM_CHANNELS;
    for (auto address : localOption.job_scheduler_options) {
        if (address == 0) continue;
        Ngs2JobSchedulerOption scheduler{};
        if (!ReadGuest(reinterpret_cast<const Ngs2JobSchedulerOption*>(address), scheduler)) GuestFault_nid_no_patch(__func__);
        if (scheduler.max_jobs < 2 || scheduler.max_jobs > 16384) return static_cast<int>(0x804A8421u);
    }
    checked = localOption;
    return SCE_NGS2_OK;
}

struct Ngs2JobPlan {
    std::array<Ngs2ContextBufferInfo, 4> buffers{};
    std::size_t size = sizeof(Ngs2System);
};

static int PlanJobs(const Ngs2SystemOption& option, Ngs2JobPlan& plan) {
    for (std::uint32_t i = 0; i < plan.buffers.size(); ++i) {
        const auto* scheduler = reinterpret_cast<const Ngs2JobSchedulerOption*>(option.job_scheduler_options[i]);
        if (scheduler == nullptr || scheduler->query_handler == nullptr) continue;
        const int result = scheduler->query_handler(scheduler, i, &plan.buffers[i]);
        if (result < 0) return result;
        const auto bytes = plan.buffers[i].host_buffer_size;
        if (bytes > SIZE_MAX - plan.size - 7) throw std::invalid_argument("NGS2: scheduler buffer size overflows");
        plan.size = (plan.size + 7) & ~std::size_t{7};
        plan.size += bytes;
    }
    return SCE_NGS2_OK;
}

static void DestroyJobs(Ngs2System& system, bool reverse) {
    for (std::size_t n = 0; n < system.jobManagers.size(); ++n) {
        auto& manager = system.jobManagers[reverse ? system.jobManagers.size() - 1 - n : n];
        if (manager.handle != 0 && manager.option.destroy_handler != nullptr) manager.option.destroy_handler(manager.handle);
        manager.handle = 0;
    }
}

static int CreateSystem(const Ngs2SystemOption& option, const Ngs2ContextBufferInfo& bufferInfo, const Ngs2BufferAllocator& allocator, Ngs2Handle* handle) {
    static std::uint32_t nextUid = 1;
    auto* system = new (Ngs2Place(&bufferInfo, sizeof(Ngs2System), alignof(Ngs2System))) Ngs2System{};
    struct Cleanup {
        Ngs2System* system;
        ~Cleanup() { if (system != nullptr) { DestroyJobs(*system, true); std::destroy_at(system); } }
    } cleanup{system};
    std::size_t offset = sizeof(Ngs2System);
    for (std::uint32_t i = 0; i < system->jobManagers.size(); ++i) {
        const auto* scheduler = reinterpret_cast<const Ngs2JobSchedulerOption*>(option.job_scheduler_options[i]);
        if (scheduler == nullptr || scheduler->query_handler == nullptr) continue;
        Ngs2ContextBufferInfo buffer{};
        const int queried = scheduler->query_handler(scheduler, i, &buffer);
        if (queried < 0) return queried;
        if (offset > SIZE_MAX - 7) throw std::invalid_argument("NGS2: scheduler buffer size overflows");
        offset = (offset + 7) & ~std::size_t{7};
        const auto lead = reinterpret_cast<std::uintptr_t>(system) - reinterpret_cast<std::uintptr_t>(bufferInfo.host_buffer);
        if (lead > bufferInfo.host_buffer_size || offset > bufferInfo.host_buffer_size - lead || buffer.host_buffer_size > bufferInfo.host_buffer_size - lead - offset) {
            throw std::invalid_argument("NGS2: scheduler buffer does not fit the system buffer");
        }
        buffer.host_buffer = reinterpret_cast<std::uint8_t*>(system) + offset;
        offset += buffer.host_buffer_size;
        if (scheduler->init_handler == nullptr) continue;
        std::uintptr_t managerHandle = 0;
        const int result = scheduler->init_handler(scheduler, i, &buffer, &managerHandle);
        if (result < 0) return result;
        auto& manager = system->jobManagers[i];
        std::memcpy(&manager.option, scheduler, offsetof(Ngs2JobSchedulerOption, reserved_tail));
        manager.handle = managerHandle;
    }
    system->option = option;
    system->bufferInfo = bufferInfo;
    system->allocator = allocator;
    const auto value = reinterpret_cast<Ngs2Handle>(system);
    auto& systems = Systems();
    if (systems.size() == systems.capacity()) {
        systems.reserve(std::max<std::size_t>(1, systems.capacity() * 2));
    }
    auto& lockMutex = SystemLockMutex();
    (void)SystemLockReleased();
    auto& locks = SystemLocks();
    std::map<Ngs2Handle, SystemLockState> pendingLock;
    pendingLock.emplace(value, SystemLockState{});
    auto lockNode = pendingLock.extract(value);
    std::lock_guard lock(lockMutex);
    if (!GuestWritable_nid_no_patch(handle, sizeof(*handle)) || !WriteGuest(handle, value)) {
        return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    }
    system->uid = nextUid++;
    systems.push_back(system);
    cleanup.system = nullptr;
    locks.insert(std::move(lockNode));
    return SCE_NGS2_OK;
}

#pragma GCC visibility push(default)

extern "C" {

int APS5_VABI sceNgs2JobSchedulerResetOption(Ngs2JobSchedulerOption* option) {
    if (option == nullptr) return static_cast<int>(0x804A8012u);
    Ngs2JobSchedulerOption reset{};
    Ngs2ResetJobSchedulerOption(reset);
    if (!WriteGuest(option, reset)) return static_cast<int>(0x804A8012u);
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemQueryBufferSize(const Ngs2SystemOption* option, Ngs2ContextBufferInfo* buffer_info) {
    if (buffer_info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    const Ngs2ContextBufferInfo cleared{};
    if (!WriteGuestBytes(buffer_info, &cleared, offsetof(Ngs2ContextBufferInfo, user_data))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2SystemOption checked{};
    const int result = CheckSystemOption(option, checked);
    if (result != SCE_NGS2_OK) return result;
    Ngs2JobPlan plan;
    const int planned = PlanJobs(checked, plan);
    if (planned < 0) return planned;
    const std::size_t size = plan.size;
    if (!WriteGuest(&buffer_info->host_buffer_size, size)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemCreate(const Ngs2SystemOption* option, const Ngs2ContextBufferInfo* buffer_info, uintptr_t* handle) {
    if (buffer_info == nullptr) return SCE_NGS2_ERROR_INVALID_BUFFER_INFO;
    Ngs2ContextBufferInfo localBufferInfo{};
    if (!ReadGuest(buffer_info, localBufferInfo) || localBufferInfo.host_buffer == nullptr) return SCE_NGS2_ERROR_INVALID_BUFFER_INFO;
    if (handle == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2SystemOption checked{};
    const int result = CheckSystemOption(option, checked);
    if (result != SCE_NGS2_OK) return result;
    const Ngs2Lock lock;
    return CreateSystem(checked, localBufferInfo, {}, handle);
}

int APS5_VABI sceNgs2SystemCreateWithAllocator(const Ngs2SystemOption* option, const Ngs2BufferAllocator* allocator, uintptr_t* handle) {
    if (allocator == nullptr) return SCE_NGS2_ERROR_INVALID_BUFFER_ALLOCATOR;
    Ngs2BufferAllocator localAllocator{};
    if (!ReadGuest(allocator, localAllocator) || localAllocator.alloc_handler == nullptr) return SCE_NGS2_ERROR_INVALID_BUFFER_ALLOCATOR;
    if (handle == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    Ngs2SystemOption checked{};
    const int result = CheckSystemOption(option, checked);
    if (result != SCE_NGS2_OK) return result;
    Ngs2JobPlan plan;
    const int planned = PlanJobs(checked, plan);
    if (planned < 0) return planned;
    Ngs2ContextBufferInfo bufferInfo{};
    const int allocated = Allocate(&localAllocator, plan.size, bufferInfo);
    if (allocated < 0) return allocated;
    const Ngs2Lock lock;
    try {
        const int created = CreateSystem(checked, bufferInfo, localAllocator, handle);
        if (created < 0) Ngs2ReleaseBuffer(localAllocator, bufferInfo, nullptr);
        return created;
    } catch (...) {
        Ngs2ReleaseBuffer(localAllocator, bufferInfo, nullptr);
        throw;
    }
}

int APS5_VABI sceNgs2SystemDestroy(uintptr_t system_handle, Ngs2ContextBufferInfo* buffer_info) {
    const Ngs2Lock lock;
    if (buffer_info != nullptr && !WriteGuest(buffer_info, Ngs2ContextBufferInfo{})) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    auto* system = Ngs2FindSystem(system_handle);
    while (system != nullptr && Ngs2ExclusiveElsewhere()) {
        Ngs2WaitOnce();
        system = Ngs2FindSystem(system_handle);
    }
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (Ngs2ControlActive(*system)) throw std::runtime_error("NGS2: destroying a system from its UserFx2 control handler is not implemented");
    if (Ngs2RenderingHere(*system)) throw std::runtime_error("NGS2: destroying a system from its own render (a voice callback) is not implemented");
    while (system != nullptr && system->voiceAccesses != 0) {
        Ngs2WaitOnce();
        system = Ngs2FindSystem(system_handle);
    }
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    auto& detached = Ngs2DetachedRacks();
    detached.reserve(detached.size() + system->racks.size());
    system->destroying = true;
    for (auto* rack : system->racks) {
        for (auto& voice : rack->voices) {
            for (auto& port : voice.ports) {
                if (port.dest != nullptr) port.detachedDest = reinterpret_cast<Ngs2Handle>(port.dest);
                port.dest = nullptr;
            }
        }
        rack->system = nullptr;
        detached.push_back({rack, rack->voices});
    }
    system->racks.clear();
    Ngs2NotifyWaiters();
    std::erase(Systems(), system);
    {
        std::lock_guard locks(SystemLockMutex());
        SystemLocks().erase(system_handle);
        SystemLockReleased().NotifyAll();
    }
    DestroyJobs(*system, false);
    const auto bufferInfo = system->bufferInfo;
    const auto allocator = system->allocator;
    std::destroy_at(system);
    return Ngs2ReleaseBuffer(allocator, bufferInfo, buffer_info);
}

int APS5_VABI sceNgs2SystemGetInfo(uintptr_t system_handle, Ngs2SystemInfo* info, size_t info_size) {
    if (info == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (info_size != sizeof(Ngs2SystemInfo)) return SCE_NGS2_ERROR_INVALID_OUT_SIZE;
    const Ngs2Lock lock;
    const auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    Ngs2SystemInfo local{};
    std::memcpy(local.name, system->option.name, sizeof(local.name));
    local.system_handle = system_handle;
    local.buffer_info = system->bufferInfo;
    local.uid = system->uid;
    local.min_grain_samples = MIN_GRAIN_SAMPLES;
    local.max_grain_samples = system->option.max_grain_samples;
    local.state_flags = 1;
    local.rack_count = static_cast<std::uint32_t>(system->racks.size());
    local.render_count = system->renderCount;
    local.sample_rate = system->option.sample_rate;
    local.num_grain_samples = system->option.num_grain_samples;
    if (!WriteGuest(info, local)) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemSetGrainSamples(uintptr_t system_handle, uint32_t num_samples) {
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (system->jobsExecuting) throw std::runtime_error("NGS2: changing grain size from an active job handler is not implemented");
    if (!ValidGrainSamples(num_samples, system->option.max_grain_samples)) return SCE_NGS2_ERROR_INVALID_NUM_GRAIN_SAMPLES;
    system->option.num_grain_samples = num_samples;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemSetSampleRate(uintptr_t system_handle, uint32_t sample_rate) {
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (system->jobsExecuting) throw std::runtime_error("NGS2: changing sample rate from an active job handler is not implemented");
    if (!ValidSampleRate(sample_rate)) return SCE_NGS2_ERROR_INVALID_SAMPLE_RATE;
    for (const auto* rack : system->racks) {
        for (const auto& voice : rack->voices) {
            for (const auto& filter : voice.filters) {
                if (filter.enabled && sample_rate != system->option.sample_rate) {
                    throw std::runtime_error("NGS2: changing the sample rate under an enabled sampler filter is not implemented");
                }
            }
        }
    }
    if (sample_rate != system->option.sample_rate) {
        for (auto* rack : system->racks) {
            for (auto& voice : rack->voices) {
                for (auto& filter : voice.customFilter) filter.pending = filter.enabled;
            }
        }
    }
    system->option.sample_rate = sample_rate;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemSetUserData(uintptr_t system_handle, uintptr_t user_data) {
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    system->userData = user_data;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemGetUserData(uintptr_t system_handle, uintptr_t* user_data) {
    const Ngs2Lock lock;
    const auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (user_data == nullptr || !WriteGuest(user_data, system->userData)) APS5_INVALID_ARG_EX;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemLock(uintptr_t system_handle) {
    if (jobWorker) throw std::runtime_error("NGS2: system locking from a render job is not implemented");
    const auto self = std::this_thread::get_id();
    std::unique_lock lock(SystemLockMutex());
    auto& locks = SystemLocks();
    SystemLockReleased().Wait(lock, [&] {
        const auto found = locks.find(system_handle);
        return found == locks.end() || found->second.depth == 0 || found->second.owner == self;
    });
    const auto found = locks.find(system_handle);
    if (found == locks.end()) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    found->second.owner = self;
    found->second.depth++;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemUnlock(uintptr_t system_handle) {
    std::lock_guard lock(SystemLockMutex());
    const auto found = SystemLocks().find(system_handle);
    if (found == SystemLocks().end()) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    ReleaseSystemLock(found->second);
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemRender(uintptr_t system_handle, const Ngs2RenderBufferInfo* buffer_info, uint32_t num_buffer_info) {
    if (jobWorker) throw std::runtime_error("NGS2: recursive system rendering from a render job is not implemented");
    const Ngs2Lock lock;
    auto* system = Ngs2FindSystem(system_handle);
    while (system != nullptr && Ngs2ExclusiveElsewhere()) {
        Ngs2WaitOnce();
        system = Ngs2FindSystem(system_handle);
    }
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    if (Ngs2ControlActive(*system)) throw std::runtime_error("NGS2: rendering a system from its UserFx2 control handler is not implemented");
    while (system != nullptr && system->controlCallbacks != 0) {
        Ngs2WaitOnce();
        system = Ngs2FindSystem(system_handle);
    }
    if (system == nullptr) return SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE;
    constexpr std::uint32_t MaxRenderBufferCount = 31;
    if (num_buffer_info > MaxRenderBufferCount) return SCE_NGS2_ERROR_INVALID_NUM_RENDER_BUFFERS;
    if (buffer_info == nullptr || num_buffer_info == 0) APS5_INVALID_ARG_EX;
    std::array<Ngs2RenderBufferInfo, MaxRenderBufferCount> localBufferInfo;
    const auto bufferInfoSize = static_cast<std::size_t>(num_buffer_info) * sizeof(localBufferInfo[0]);
    if (!ReadGuestBytes(localBufferInfo.data(), buffer_info, bufferInfoSize)) APS5_INVALID_ARG_EX;
    const auto* buffers = localBufferInfo.data();
    for (std::uint32_t i = 0; i < num_buffer_info; i++) {
        const auto waveform_type = buffers[i].waveform_type;
        if (waveform_type != SCE_NGS2_WAVEFORM_TYPE_PCM_I16L && waveform_type != SCE_NGS2_WAVEFORM_TYPE_PCM_I16B &&
            waveform_type != SCE_NGS2_WAVEFORM_TYPE_PCM_F32L && waveform_type != SCE_NGS2_WAVEFORM_TYPE_PCM_F32B) {
            return SCE_NGS2_ERROR_INVALID_WAVEFORM_TYPE;
        }
        if (buffers[i].buffer == nullptr) return SCE_NGS2_ERROR_INVALID_RENDER_BUFFER;
    }
    if (PS4_LIBRARY &&
        std::any_of(buffers, buffers + num_buffer_info, [](const Ngs2RenderBufferInfo& info) { return Ngs2Ps4UnsupportedBufferChannels(info.num_channels); })) {
        Ngs2RenderRefused(*system, buffers, num_buffer_info);
        return SCE_NGS2_ERROR_PS4_INVALID_NUM_CHANNELS;
    }
    SystemLockState* state = nullptr;
    {
        const auto self = std::this_thread::get_id();
        std::lock_guard locks(SystemLockMutex());
        auto& found = SystemLocks().at(system_handle);
        if (found.depth != 0 && found.owner != self) {
            Ngs2RenderSilence(*system, buffers, num_buffer_info);
            return SCE_NGS2_OK;
        }
        found.owner = self;
        found.depth++;
        state = &found;
    }
    Ngs2EnterExclusive();
    system->renderDepth++;
    struct Release {
        SystemLockState* state;
        Ngs2System* system;
        ~Release() {
            system->renderDepth--;
            Ngs2LeaveExclusive();
            Ngs2NotifyWaiters();
            std::lock_guard locks(SystemLockMutex());
            ReleaseSystemLock(*state);
        }
    } release{state, system};
    Ngs2RenderSystem(*system, buffers, num_buffer_info);
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemResetOption(Ngs2SystemOption* option) {
    if (option == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (!WriteGuest(option, DefaultSystemOption())) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2ReportRegisterHandler(uint32_t report_type, Ngs2ReportHandler handler, uintptr_t user_data, Ngs2Handle* out_handle) {
    if (out_handle == nullptr) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    if (handler == nullptr) APS5_INVALID_ARG_EX;
    const Ngs2Lock lock;
    std::unique_ptr<Ngs2ReportRegistration> registration(new Ngs2ReportRegistration{report_type, handler, user_data});
    if (!WriteGuest(out_handle, reinterpret_cast<Ngs2Handle>(registration.get()))) return SCE_NGS2_ERROR_INVALID_OUT_ADDRESS;
    ReportRegistrations().push_back(registration.release());
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2ReportUnregisterHandler(Ngs2Handle report_handle) {
    const Ngs2Lock lock;
    auto& registrations = ReportRegistrations();
    const auto found = std::find(registrations.begin(), registrations.end(), reinterpret_cast<Ngs2ReportRegistration*>(report_handle));
    if (found == registrations.end()) throw std::runtime_error("NGS2: unregistering a report handler that is not registered");
    Ngs2ReportRegistration* registration = *found;
    registrations.erase(found);
    delete registration;
    return SCE_NGS2_OK;
}

int APS5_VABI sceNgs2SystemEnumHandles(uintptr_t* out_handles, uint32_t max_handles) {
    constexpr int invalid_argument = static_cast<int>(0x804A0053);
    if (max_handles != 0 && out_handles == nullptr) return invalid_argument;
    const Ngs2Lock lock;
    uint32_t count = 0;
    for (const auto* system : Systems()) {
        if (out_handles != nullptr && count < max_handles && !WriteGuest(out_handles + count, reinterpret_cast<uintptr_t>(system))) return invalid_argument;
        ++count;
    }
    return static_cast<int>(count);
}

int APS5_VABI sceNgs2SystemEnumRackHandles(uintptr_t system_handle, uintptr_t* out_handles, uint32_t max_handles) {
    constexpr int invalid_argument = static_cast<int>(0x804A0053);
    constexpr int invalid_system_handle = static_cast<int>(0x804A0230);
    if (max_handles != 0 && out_handles == nullptr) return invalid_argument;
    const Ngs2Lock lock;
    const auto* system = Ngs2FindSystem(system_handle);
    if (system == nullptr) return invalid_system_handle;
    uint32_t count = 0;
    for (const auto* rack : system->racks) {
        if (out_handles != nullptr && count < max_handles && !WriteGuest(out_handles + count, reinterpret_cast<uintptr_t>(rack))) return invalid_argument;
        ++count;
    }
    return static_cast<int>(count);
}

int APS5_VABI sceNgs2FftQuerySize(std::uint32_t length, std::uint32_t flags, std::uint64_t* size) {
    static constexpr std::uint32_t samples[] = {64, 128, 256, 512, 1024};
    if (size == nullptr || length < 8 || length > 12) return -1;
    std::uint32_t count = samples[length - 8];
    if ((flags & 2) != 0) count /= 2;
    if (!WriteGuest(size, static_cast<std::uint64_t>(count) * 2 * 16 + 64)) return -1;
    return 0;
}

int APS5_VABI sceNgs2ParseWaveformUser(std::uintptr_t handler, std::uintptr_t user_data, Ngs2WaveformInfo* out_info) {
    constexpr int invalid_out_address = static_cast<int>(0x804A0053);
    constexpr int invalid_handler = static_cast<int>(0x804A0408);
    constexpr std::uint64_t max_waveform_bytes = 256ull * 1024 * 1024;
    if (out_info == nullptr) return invalid_out_address;
    if (handler == 0) return invalid_handler;
    const auto read = reinterpret_cast<Ngs2ParseReadHandler>(handler);
    std::uint8_t header[12] = {};
    if (read(user_data, 0, header, sizeof(header)) < 0) return invalid_handler;
    std::uint64_t waveform_end = 0;
    if (std::memcmp(header, "VAGp", 4) == 0) {
        std::uint8_t data_size[4] = {};
        if (read(user_data, 12, data_size, sizeof(data_size)) < 0) return invalid_handler;
        waveform_end = 0x30ull + (static_cast<std::uint32_t>(data_size[0]) << 24 | static_cast<std::uint32_t>(data_size[1]) << 16 |
                                  static_cast<std::uint32_t>(data_size[2]) << 8 | static_cast<std::uint32_t>(data_size[3]));
    } else {
        if (std::memcmp(header, "RIFF", 4) != 0 || std::memcmp(header + 8, "WAVE", 4) != 0)
            return SCE_NGS2_ERROR_UNKNOWN_WAVEFORM_FORMAT;
        const std::uint32_t riff_size = static_cast<std::uint32_t>(header[4]) | static_cast<std::uint32_t>(header[5]) << 8 |
                                        static_cast<std::uint32_t>(header[6]) << 16 | static_cast<std::uint32_t>(header[7]) << 24;
        waveform_end = 8ull + riff_size;
    }
    if (waveform_end < 12 || waveform_end > max_waveform_bytes) return SCE_NGS2_ERROR_INVALID_WAVEFORM_DATA;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(waveform_end));
    if (read(user_data, 0, bytes.data(), bytes.size()) < 0) return invalid_handler;
    return sceNgs2ParseWaveformData(bytes.data(), bytes.size(), out_info);
}

}

#pragma GCC visibility pop
