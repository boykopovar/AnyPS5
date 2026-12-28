#include "prx/libSceNgs2.native/tests/Ngs2Test.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

struct MappedHandles {
    std::uint8_t* base = nullptr;
    std::size_t pageSize = 0;

    MappedHandles() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        std::memset(base, 0xA5, 2 * pageSize);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        pageSize = static_cast<std::size_t>(size);
        void* mapped = mmap(nullptr, 2 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<std::uint8_t*>(mapped);
        std::memset(base, 0xA5, 2 * pageSize);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
#endif
    }

    ~MappedHandles() {
        if (base == nullptr) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, 2 * pageSize);
#endif
    }

    uintptr_t* ReadOnly() const {
        return reinterpret_cast<uintptr_t*>(base + pageSize);
    }

    uintptr_t* Straddling() const {
        return reinterpret_cast<uintptr_t*>(base + pageSize - sizeof(uintptr_t) / 2);
    }

    bool StraddlingPrefixUntouched() const {
        const auto* bytes = base + pageSize - sizeof(uintptr_t) / 2;
        for (std::size_t i = 0; i < sizeof(uintptr_t) / 2; ++i) {
            if (bytes[i] != 0xA5) return false;
        }
        return true;
    }

    bool ReadOnlyUntouched() const {
        const auto* bytes = base + pageSize;
        for (std::size_t i = 0; i < sizeof(uintptr_t); ++i) {
            if (bytes[i] != 0xA5) return false;
        }
        return true;
    }
};

struct AllocatorState {
    int live = 0;
    int allocCalls = 0;
    int freeCalls = 0;
    bool fail = false;
    void* lastBuffer = nullptr;
};

AllocatorState allocatorState;

std::int32_t APS5_VABI TrackAlloc(Ngs2ContextBufferInfo* info) {
    ++allocatorState.allocCalls;
    if (allocatorState.fail) return static_cast<std::int32_t>(0x8002000Cu);
    info->host_buffer = std::calloc(1, info->host_buffer_size);
    Require(info->host_buffer != nullptr);
    allocatorState.lastBuffer = info->host_buffer;
    ++allocatorState.live;
    return SCE_NGS2_OK;
}

std::int32_t APS5_VABI TrackFree(Ngs2ContextBufferInfo* info) {
    ++allocatorState.freeCalls;
    std::free(info->host_buffer);
    --allocatorState.live;
    return SCE_NGS2_OK;
}

struct JobState {
    struct SlotHandle {
        JobState* state;
        std::uint32_t slot;
    };
    std::array<SlotHandle, 4> handles{};
    std::vector<int> events;
};

int APS5_VABI JobQuery(const Ngs2JobSchedulerOption* option, std::uint32_t slot, Ngs2ContextBufferInfo* buffer) {
    auto& state = *reinterpret_cast<JobState*>(option->user_data);
    state.events.push_back(10 + static_cast<int>(slot));
    *buffer = {};
    buffer->host_buffer_size = 64;
    return SCE_NGS2_OK;
}

int APS5_VABI JobInit(const Ngs2JobSchedulerOption* option, std::uint32_t slot, Ngs2ContextBufferInfo* buffer, std::uintptr_t* handle) {
    auto& state = *reinterpret_cast<JobState*>(option->user_data);
    Require(buffer->host_buffer != nullptr && buffer->host_buffer_size == 64);
    state.events.push_back(20 + static_cast<int>(slot));
    state.handles[slot] = {&state, slot};
    *handle = reinterpret_cast<std::uintptr_t>(&state.handles[slot]);
    return SCE_NGS2_OK;
}

int APS5_VABI JobDestroy(std::uintptr_t handle) {
    const auto& slot = *reinterpret_cast<JobState::SlotHandle*>(handle);
    slot.state->events.push_back(30 + static_cast<int>(slot.slot));
    return SCE_NGS2_OK;
}

struct FxState {
    std::vector<std::uint32_t> setupVoices;
    std::vector<std::uint32_t> cleanupVoices;
};

FxState fxState;

std::int32_t APS5_VABI FxSetup(Ngs2UserFx2SetupContext* context) {
    fxState.setupVoices.push_back(context->voice_index);
    return SCE_NGS2_OK;
}

std::int32_t APS5_VABI FxCleanup(Ngs2UserFx2CleanupContext* context) {
    fxState.cleanupVoices.push_back(context->voice_index);
    return SCE_NGS2_OK;
}

std::int32_t APS5_VABI FxProcess(Ngs2UserFx2ProcessContext*) {
    return SCE_NGS2_OK;
}

Ngs2CustomUserFx2ModuleOption MakeFxModule() {
    return {{sizeof(Ngs2CustomUserFx2ModuleOption)}, FxSetup, FxCleanup, nullptr, FxProcess, sizeof(float), sizeof(float), 8, 0};
}

Ngs2CustomSubmixerRackOption MakeFxRackOption(const Ngs2CustomUserFx2ModuleOption& module) {
    Ngs2CustomSubmixerRackOption option{};
    auto& common = option.custom_rack_option.rack_option;
    common.size = sizeof(option);
    common.max_grain_samples = 512;
    common.max_voices = 2;
    common.max_matrices = 1;
    common.max_ports = 1;
    option.custom_rack_option.num_buffers = 1;
    option.custom_rack_option.state_size = 16;
    option.custom_rack_option.num_modules = 1;
    option.custom_rack_option.module[0].option = &module.custom_module_option;
    option.custom_rack_option.module[0].module_id = SCE_NGS2_CUSTOM_MODULE_ID_USER_FX2;
    option.custom_rack_option.module[0].state_size = 16;
    option.max_channels = 2;
    option.max_inputs = 1;
    return option;
}

Ngs2SystemOption MakeSystemOption(std::array<Ngs2JobSchedulerOption, 4>& schedulers, JobState& state) {
    Ngs2SystemOption option{};
    option.size = sizeof(option);
    option.max_grain_samples = 512;
    option.num_grain_samples = 256;
    option.sample_rate = 48000;
    option.max_voice_channels = 8;
    for (std::size_t i = 0; i < 2; ++i) {
        auto& scheduler = schedulers[i];
        scheduler = {};
        scheduler.user_data = reinterpret_cast<std::uintptr_t>(&state);
        scheduler.query_handler = JobQuery;
        scheduler.init_handler = JobInit;
        scheduler.destroy_handler = JobDestroy;
        scheduler.max_jobs = 16;
        option.job_scheduler_options[i] = reinterpret_cast<std::uintptr_t>(&scheduler);
    }
    return option;
}

void CheckSystemCreates(const MappedHandles& mapped) {
    const auto unmapped = reinterpret_cast<uintptr_t*>(std::uintptr_t{0x10});
    const std::array<uintptr_t*, 3> badHandles{unmapped, mapped.ReadOnly(), mapped.Straddling()};
    const Ngs2BufferAllocator allocator{TrackAlloc, TrackFree, 0};

    for (bool withAllocator : {false, true}) {
        for (auto* target : badHandles) {
            JobState jobState;
            std::array<Ngs2JobSchedulerOption, 4> schedulers{};
            const auto option = MakeSystemOption(schedulers, jobState);
            Ngs2ContextBufferInfo query{};
            Require(sceNgs2SystemQueryBufferSize(&option, &query) == SCE_NGS2_OK);
            const auto buffer = Buffer(query);
            jobState.events.clear();
            allocatorState = {};
            const int systemsBefore = sceNgs2SystemEnumHandles(nullptr, 0);

            errno = 73;
            const int result = withAllocator ? sceNgs2SystemCreateWithAllocator(&option, &allocator, target)
                                             : sceNgs2SystemCreate(&option, &buffer, target);
            Require(result == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
            Require(errno == 73);
            Require(sceNgs2SystemEnumHandles(nullptr, 0) == systemsBefore);
            Require(mapped.ReadOnlyUntouched() && mapped.StraddlingPrefixUntouched());
            const auto candidateHandle = reinterpret_cast<uintptr_t>(withAllocator ? allocatorState.lastBuffer : buffer.host_buffer);
            Require(candidateHandle != 0);
            Require(sceNgs2SystemLock(candidateHandle) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
            Require(sceNgs2SystemUnlock(candidateHandle) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
            const std::vector<int> expectedEvents = withAllocator
                ? std::vector<int>{10, 11, 10, 20, 11, 21, 31, 30}
                : std::vector<int>{10, 20, 11, 21, 31, 30};
            Require(jobState.events == expectedEvents);
            if (withAllocator) {
                Require(allocatorState.allocCalls == 1 && allocatorState.freeCalls == 1 && allocatorState.live == 0);
            } else {
                Require(allocatorState.allocCalls == 0 && allocatorState.freeCalls == 0 && allocatorState.live == 0);
            }
        }
    }

    allocatorState = {};
    allocatorState.fail = true;
    constexpr uintptr_t sentinel = 0x5a5a;
    uintptr_t handle = sentinel;
    Require(sceNgs2SystemCreateWithAllocator(nullptr, &allocator, &handle) == static_cast<int>(0x8002000Cu));
    Require(handle == sentinel && allocatorState.allocCalls == 1 && allocatorState.freeCalls == 0 && allocatorState.live == 0);

    allocatorState = {};
    const int systemsBase = sceNgs2SystemEnumHandles(nullptr, 0);
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2SystemQueryBufferSize(nullptr, &query) == SCE_NGS2_OK);
    std::array<Ngs2ContextBufferInfo, 3> directBuffers{Buffer(query), Buffer(query), Buffer(query)};
    std::array<uintptr_t, 5> systems{};
    for (std::size_t i = 0; i < systems.size(); ++i) {
        const int created = (i % 2 == 0) ? sceNgs2SystemCreate(nullptr, &directBuffers[i / 2], &systems[i])
                                         : sceNgs2SystemCreateWithAllocator(nullptr, &allocator, &systems[i]);
        Require(created == SCE_NGS2_OK && systems[i] != 0);
        Require(sceNgs2SystemLock(systems[i]) == SCE_NGS2_OK);
        Require(sceNgs2SystemUnlock(systems[i]) == SCE_NGS2_OK);
    }
    Require(allocatorState.live == 2);
    Require(sceNgs2SystemEnumHandles(nullptr, 0) == systemsBase + static_cast<int>(systems.size()));
    for (const auto systemHandle : systems) {
        Require(sceNgs2SystemDestroy(systemHandle, nullptr) == SCE_NGS2_OK);
        Require(sceNgs2SystemLock(systemHandle) == SCE_NGS2_ERROR_INVALID_SYSTEM_HANDLE);
    }
    Require(allocatorState.live == 0);
    Require(sceNgs2SystemEnumHandles(nullptr, 0) == systemsBase);
}

void CheckRackCreates(const MappedHandles& mapped) {
    const auto unmapped = reinterpret_cast<uintptr_t*>(std::uintptr_t{0x10});
    const std::array<uintptr_t*, 3> badHandles{unmapped, mapped.ReadOnly(), mapped.Straddling()};
    const Ngs2BufferAllocator allocator{TrackAlloc, TrackFree, 0};

    const auto system = CreateSystem();
    const auto firstRack = CreateRack(system, SCE_NGS2_RACK_ID_SUBMIXER);
    Ngs2RackInfo firstInfo{};
    Require(sceNgs2RackGetInfo(firstRack, &firstInfo, sizeof(firstInfo)) == SCE_NGS2_OK);
    const auto racksBefore = sceNgs2SystemEnumRackHandles(system, nullptr, 0);
    Require(racksBefore == 1);

    const auto fxModule = MakeFxModule();
    const auto fxOption = MakeFxRackOption(fxModule);

    for (bool customFx : {false, true}) {
        for (bool withAllocator : {false, true}) {
            for (auto* target : badHandles) {
                const std::uint32_t rackId = customFx ? SCE_NGS2_RACK_ID_CUSTOM_SUBMIXER : SCE_NGS2_RACK_ID_SUBMIXER;
                const Ngs2RackOption* option = customFx ? &fxOption.custom_rack_option.rack_option : nullptr;
                Ngs2ContextBufferInfo query{};
                Require(sceNgs2RackQueryBufferSize(rackId, option, &query) == SCE_NGS2_OK);
                const auto buffer = Buffer(query);
                allocatorState = {};
                fxState = {};

                errno = 73;
                const int result = withAllocator ? sceNgs2RackCreateWithAllocator(system, rackId, option, &allocator, target)
                                                 : sceNgs2RackCreate(system, rackId, option, &buffer, target);
                Require(result == SCE_NGS2_ERROR_INVALID_OUT_ADDRESS);
                Require(errno == 73);
                Require(sceNgs2SystemEnumRackHandles(system, nullptr, 0) == racksBefore);
                Require(mapped.ReadOnlyUntouched() && mapped.StraddlingPrefixUntouched());
                if (customFx) {
                    const std::vector<std::uint32_t> expectedVoices{0, 1};
                    Require(fxState.setupVoices == expectedVoices);
                    Require(fxState.cleanupVoices == expectedVoices);
                }
                if (withAllocator) {
                    Require(allocatorState.allocCalls == 1 && allocatorState.freeCalls == 1 && allocatorState.live == 0);
                } else {
                    Require(allocatorState.allocCalls == 0 && allocatorState.freeCalls == 0 && allocatorState.live == 0);
                }
            }
        }
    }

    allocatorState = {};
    Ngs2ContextBufferInfo query{};
    Require(sceNgs2RackQueryBufferSize(SCE_NGS2_RACK_ID_SUBMIXER, nullptr, &query) == SCE_NGS2_OK);
    std::array<Ngs2ContextBufferInfo, 2> directBuffers{Buffer(query), Buffer(query)};
    std::array<uintptr_t, 4> extraRacks{};
    for (std::size_t i = 0; i < extraRacks.size(); ++i) {
        const int created = (i % 2 == 0)
            ? sceNgs2RackCreate(system, SCE_NGS2_RACK_ID_SUBMIXER, nullptr, &directBuffers[i / 2], &extraRacks[i])
            : sceNgs2RackCreateWithAllocator(system, SCE_NGS2_RACK_ID_SUBMIXER, nullptr, &allocator, &extraRacks[i]);
        Require(created == SCE_NGS2_OK && extraRacks[i] != 0);
        Ngs2RackInfo info{};
        Require(sceNgs2RackGetInfo(extraRacks[i], &info, sizeof(info)) == SCE_NGS2_OK);
        Require(info.uid == firstInfo.uid + static_cast<std::uint32_t>(i + 1));
    }
    Require(allocatorState.live == 2);
    Require(sceNgs2SystemEnumRackHandles(system, nullptr, 0) == 1 + static_cast<int>(extraRacks.size()));
    for (const auto rackHandle : extraRacks) {
        Require(sceNgs2RackDestroy(rackHandle, nullptr) == SCE_NGS2_OK);
    }
    Require(allocatorState.live == 0);
    Require(sceNgs2SystemDestroy(system, nullptr) == SCE_NGS2_OK);
}

}

int main() {
    MappedHandles mapped;
    CheckSystemCreates(mapped);
    CheckRackCreates(mapped);
    return 0;
}
