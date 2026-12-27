#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/WorkerAffinity.hpp"
#include "prx/libc/include/CpuTopology.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

namespace {

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
}

#ifdef _WIN32
template <typename Function>
Function Kernel32(const char* name) {
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), name)));
}

std::vector<CpuTopology::CpuSet> Sets() {
    using GetInformation = BOOL(WINAPI*)(PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);
    static const auto getInformation = Kernel32<GetInformation>("GetSystemCpuSetInformation");
    std::vector<CpuTopology::CpuSet> sets;
    if (getInformation == nullptr) return sets;
    ULONG bytes = 0;
    getInformation(nullptr, 0, &bytes, GetCurrentProcess(), 0);
    std::vector<unsigned char> buffer(bytes);
    Require(bytes != 0 && getInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer.data()), bytes, &bytes, GetCurrentProcess(), 0), "GetSystemCpuSetInformation failed");
    const auto process = CpuTopology::Get().process;
    for (ULONG offset = 0; offset + sizeof(SYSTEM_CPU_SET_INFORMATION) <= bytes;) {
        const auto* entry = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buffer.data() + offset);
        if (entry->Size == 0 || offset + entry->Size > bytes) break;
        offset += entry->Size;
        if (entry->Type != CpuSetInformation) continue;
        const auto& set = entry->CpuSet;
        if (set.Group == 0 && process != 0 && (set.LogicalProcessorIndex >= 64 || ((process >> set.LogicalProcessorIndex) & 1u) == 0)) continue;
        sets.push_back({set.Id, set.Group, set.LogicalProcessorIndex, set.CoreIndex, set.EfficiencyClass, set.LastLevelCacheIndex, set.Parked != 0});
    }
    return sets;
}

std::vector<int> ReservedThreadSelection() {
    using GetSelected = BOOL(WINAPI*)(HANDLE, PULONG, ULONG, PULONG);
    static const auto getSelected = Kernel32<GetSelected>("GetThreadSelectedCpuSets");
    Require(getSelected != nullptr, "GetThreadSelectedCpuSets is unavailable");
    ULONG count = 0;
    getSelected(GetCurrentThread(), nullptr, 0, &count);
    std::vector<int> ids;
    if (count == 0) return ids;
    std::vector<ULONG> selected(count);
    Require(getSelected(GetCurrentThread(), selected.data(), count, &count) != 0, "GetThreadSelectedCpuSets failed");
    for (ULONG i = 0; i < count; ++i) ids.push_back(static_cast<int>(selected[i]));
    return ids;
}

std::vector<int> Allowed() {
    auto ids = ReservedThreadSelection();
    if (ids.empty()) {
        for (const auto& set : Sets()) ids.push_back(static_cast<int>(set.id));
    }
    return ids;
}

void SetVariable(const char* name, const char* value) {
    _putenv_s(name, value);
}

void ClearVariable(const char* name) {
    _putenv_s(name, "");
}
#elif defined(__linux__)
std::vector<CpuTopology::CpuSet> Sets() {
    const auto& layout = CpuTopology::Get();
    return CpuTopology::SysfsCpuSets("/sys/devices/system/cpu", layout.process, layout.hybrid ? layout.efficient : 0);
}

std::vector<int> Allowed() {
    cpu_set_t set;
    CPU_ZERO(&set);
    Require(sched_getaffinity(0, sizeof(set), &set) == 0, "sched_getaffinity failed");
    std::vector<int> cpus;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (CPU_ISSET(cpu, &set)) cpus.push_back(cpu);
    }
    return cpus;
}

std::vector<int> ReservedThreadSelection() {
    return Allowed();
}

void SetVariable(const char* name, const char* value) {
    setenv(name, value, 1);
}

void ClearVariable(const char* name) {
    unsetenv(name);
}
#endif

#if defined(_WIN32) || defined(__linux__)
bool Contains(const std::vector<int>& cpus, int cpu) {
    for (const auto value : cpus) {
        if (value == cpu) return true;
    }
    return false;
}
#endif

}

int main(int argc, char** argv) {
#if !defined(_WIN32) && !defined(__linux__)
    static_cast<void>(argc);
    static_cast<void>(argv);
    std::puts("worker affinity reservation is checked on Windows and Linux");
    return 77;
#else
    ClearVariable("APS5_NO_COMMITTER_CORE");
    ClearVariable("APS5_NO_FINISHER_CORE");
    ClearVariable("APS5_NO_GRAPHICS_QUEUE_CORE");
    ClearVariable("APS5_NO_WORKERS_ON_COMMITTER_CORE");
    ClearVariable("APS5_NO_WORKERS_ON_GRAPHICS_QUEUE_SIBLING");
    ClearVariable("APS5_WORKER_AFFINITY_MASK");
    SetVariable("APS5_NO_WORKER_AFFINITY", "1");
    bool graphicsFirst = false;
    bool noWorkersOnCommitter = false;
    bool noGraphicsSibling = false;
    const char* requested = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--graphics-first") == 0) graphicsFirst = true;
        else if (std::strcmp(argv[i], "--no-workers-on-committer") == 0) noWorkersOnCommitter = true;
        else if (std::strcmp(argv[i], "--no-graphics-sibling") == 0) noGraphicsSibling = true;
        else if (requested == nullptr) requested = argv[i];
    }
    if (noWorkersOnCommitter) SetVariable("APS5_NO_WORKERS_ON_COMMITTER_CORE", "1");
    if (noGraphicsSibling) SetVariable("APS5_NO_WORKERS_ON_GRAPHICS_QUEUE_SIBLING", "1");
    if (requested != nullptr) SetVariable("APS5_COMMITTER_CPU", requested);
    else ClearVariable("APS5_COMMITTER_CPU");
    const auto sets = Sets();
    const auto expected = CpuTopology::ChooseReservedCore(sets, {}, requested != nullptr ? std::optional<unsigned>(static_cast<unsigned>(std::strtoul(requested, nullptr, 10))) : std::nullopt);
    if (!expected.has_value()) {
        std::puts("this host reserves no committer core");
        return 77;
    }
    const auto before = Allowed();
    std::promise<void> workerNoted;
    std::promise<void> workerRelease;
    std::vector<int> worker;
    std::thread workerThread([&] {
        AgcDriver::DriverDetail::PinWorkerThread("queue worker");
        workerNoted.set_value();
        workerRelease.get_future().wait();
        worker = ReservedThreadSelection();
    });
    workerNoted.get_future().wait();
    std::vector<int> committer;
    std::vector<int> committerAfterFinisher;
    std::promise<void> reserved;
    std::promise<void> finisherReserved;
    std::thread thread;
    const auto reserveCommitter = [&] {
        thread = std::thread([&] {
            AgcDriver::DriverDetail::ReserveCommitterCore();
            committer = ReservedThreadSelection();
            reserved.set_value();
            finisherReserved.get_future().wait();
            committerAfterFinisher = ReservedThreadSelection();
        });
        reserved.get_future().wait();
    };
    std::vector<int> finisher;
    std::promise<void> finisherDone;
    std::promise<void> finisherRelease;
    std::thread finisherThread;
    const auto reserveFinisher = [&] {
        finisherThread = std::thread([&] {
            AgcDriver::DriverDetail::ReserveFinisherCore();
            finisher = ReservedThreadSelection();
            finisherDone.set_value();
            finisherRelease.get_future().wait();
        });
        finisherDone.get_future().wait();
    };
    std::vector<int> graphics;
    std::vector<int> graphicsFinal;
    std::promise<void> graphicsReserved;
    std::promise<void> graphicsRelease;
    std::thread graphicsThread;
    const auto reserveGraphics = [&] {
        graphicsThread = std::thread([&] {
            AgcDriver::DriverDetail::ReserveGraphicsQueueCore();
            graphics = ReservedThreadSelection();
            graphicsReserved.set_value();
            graphicsRelease.get_future().wait();
            graphicsFinal = ReservedThreadSelection();
        });
        graphicsReserved.get_future().wait();
    };
    std::vector<int> after;
    std::vector<int> afterFinisher;
    std::vector<int> afterGraphics;
    if (graphicsFirst) {
        reserveGraphics();
        afterGraphics = Allowed();
        reserveCommitter();
        after = Allowed();
        reserveFinisher();
        afterFinisher = Allowed();
    } else {
        reserveCommitter();
        after = Allowed();
        reserveFinisher();
        afterFinisher = Allowed();
        reserveGraphics();
        afterGraphics = Allowed();
    }
    finisherReserved.set_value();
    thread.join();
    graphicsRelease.set_value();
    graphicsThread.join();
    finisherRelease.set_value();
    finisherThread.join();
    workerRelease.set_value();
    workerThread.join();
#ifdef _WIN32
    static_cast<void>(before);
    if (requested == nullptr && committer.empty() && !CpuTopology::ChooseReservedCore(Sets(), {}, std::nullopt).has_value()) {
        std::puts("this host reserves no committer core");
        return 77;
    }
    Require(committer.size() == 1, "the committer does not select its reserved CPU set alone");
    const int chosen = committer.front();
    const auto committerCore = std::ranges::find(sets, static_cast<std::uint32_t>(chosen), &CpuTopology::CpuSet::id);
    Require(committerCore != sets.end(), "the committer selects an unknown CPU set");
    Require(chosen == static_cast<int>(expected->chosen.id), requested != nullptr ? "an explicit APS5_COMMITTER_CPU did not select the requested CPU set" : "the committer did not reserve the highest unparked core");
    Require(committerAfterFinisher == committer, "the finisher reservation changed the committer's CPU set selection");
#else
    const int chosen = static_cast<int>(expected->chosen.id);
    Require(Contains(committer, chosen), "the committer is not allowed its reserved processor");
    if (requested != nullptr) {
        Require(committer.size() == 1, "an explicit APS5_COMMITTER_CPU did not pin the committer to that processor alone");
    } else {
        Require(committer.size() > 1 && committer.size() <= before.size(), "the committer was pinned to one processor instead of its core and the unreserved ones");
    }
#endif
    Require(!Contains(after, chosen), "another thread of the process kept the reserved processor");
#ifdef _WIN32
    const auto onCoreOf = [&](const std::vector<int>& ids, const CpuTopology::CpuSet& reservedSet) {
        return std::ranges::any_of(sets, [&](const auto& set) { return set.group == reservedSet.group && set.core == reservedSet.core && Contains(ids, static_cast<int>(set.id)); });
    };
    Require(!onCoreOf(after, *committerCore), "another thread of the process kept a processor of the committer's core");
    const auto second = CpuTopology::ChooseReservedCore(Sets(), {*committerCore}, std::nullopt);
    if (second.has_value() || !finisher.empty()) {
        const auto own = std::ranges::find_if(finisher, [&](int id) { return !Contains(afterFinisher, id); });
        Require(own != finisher.end(), "the finisher does not select a CPU set of its own");
        const int finisherChosen = *own;
        const auto finisherCore = std::ranges::find(sets, static_cast<std::uint32_t>(finisherChosen), &CpuTopology::CpuSet::id);
        Require(finisherCore != sets.end(), "the finisher selects an unknown CPU set");
        Require(second.has_value() && finisherCore->group == second->chosen.group && finisherCore->core == second->chosen.core, "the finisher did not reserve the next unparked core");
        Require(!onCoreOf(finisher, *committerCore), "the finisher selected the committer's physical core");
        Require(!onCoreOf(afterFinisher, *finisherCore), "another thread of the process kept a processor of the finisher's core");
        bool singleCache = !sets.empty();
        for (const auto& set : sets) singleCache = singleCache && set.lastLevelCacheKnown && set.group == committerCore->group && set.lastLevelCache == committerCore->lastLevelCache;
        const bool committerShared = singleCache && !noWorkersOnCommitter;
        Require(!Contains(worker, chosen), "a queue worker may run on the draw committer's single selected processor");
        if (committerShared) {
            const auto sibling = std::ranges::find_if(sets, [&](const auto& set) { return set.group == committerCore->group && set.core == committerCore->core && set.id != committerCore->id; });
            if (sibling != sets.end()) Require(Contains(worker, static_cast<int>(sibling->id)), "a queue worker may not run on the draw committer's sibling processor");
        } else {
            Require(!onCoreOf(worker, *committerCore), "a queue worker kept a processor of the draw committer's core when sharing is off");
        }
        const auto third = CpuTopology::ChooseReservedCore(Sets(), {*committerCore, *finisherCore}, std::nullopt);
        if (third.has_value() || !graphics.empty()) {
            const auto graphicsOwn = std::ranges::find_if(graphics, [&](int id) { return !Contains(afterGraphics, id); });
            Require(graphicsOwn != graphics.end(), "the graphics queue worker does not select a CPU set of its own");
            const int graphicsChosen = *graphicsOwn;
            const auto graphicsCore = std::ranges::find(sets, static_cast<std::uint32_t>(graphicsChosen), &CpuTopology::CpuSet::id);
            Require(graphicsCore != sets.end(), "the graphics queue worker selects an unknown CPU set");
            Require(third.has_value() && graphicsChosen == static_cast<int>(third->chosen.id), "the graphics queue worker did not reserve the next unparked core");
            Require(Contains(graphicsFinal, graphicsChosen), "the graphics queue worker lost its reserved CPU set after later reservations");
            Require(!onCoreOf(graphicsFinal, *committerCore), "the graphics queue worker kept the committer's physical core");
            Require(!onCoreOf(graphicsFinal, *finisherCore), "the graphics queue worker kept the finisher's physical core");
            Require(!onCoreOf(afterGraphics, *graphicsCore), "another thread of the process kept a processor of the graphics queue worker's core");
            const bool siblingOpen = !noGraphicsSibling;
            const bool pipelineCacheSibling = false;
            for (const auto& set : sets) {
                if (set.group != graphicsCore->group || set.core != graphicsCore->core || set.id == graphicsCore->id) continue;
                if (pipelineCacheSibling) continue;
                if (siblingOpen) Require(Contains(worker, static_cast<int>(set.id)), "a queue worker may not run on the graphics queue worker's sibling processor");
                else Require(!Contains(worker, static_cast<int>(set.id)), "APS5_NO_WORKERS_ON_GRAPHICS_QUEUE_SIBLING left a queue worker on the graphics queue worker's sibling processor");
            }
            if (graphicsFirst) {
                Require(Contains(afterGraphics, chosen), "the graphics queue worker reservation moved another thread off the committer's future core");
                if (second.has_value()) Require(Contains(afterGraphics, static_cast<int>(second->chosen.id)), "the graphics queue worker reservation moved another thread off the finisher's future core");
            }
        }
#else
    const auto second = CpuTopology::ChooseReservedCore(sets, {expected->chosen}, std::nullopt);
    if (second.has_value()) {
        const int finisherChosen = static_cast<int>(second->chosen.id);
        Require(Contains(finisher, finisherChosen) && !Contains(finisher, chosen), "the finisher is not allowed its own reserved processor alone among the reserved ones");
        Require(!Contains(committerAfterFinisher, finisherChosen), "the committer kept the processor the finisher reserved after it");
        Require(Contains(committerAfterFinisher, chosen), "the finisher reservation took the committer off its reserved processor");
        bool singleCache = !sets.empty();
        for (const auto& set : sets) singleCache = singleCache && set.lastLevelCacheKnown && set.group == expected->chosen.group && set.lastLevelCache == expected->chosen.lastLevelCache;
        const bool committerShared = singleCache && !noWorkersOnCommitter;
        if (committerShared && requested == nullptr) {
            Require(Contains(worker, chosen), "a queue worker may not run on the draw committer's reserved core");
        } else {
            Require(!Contains(worker, chosen), "a queue worker may run on the draw committer's reserved core when it should not");
        }
        if (committerShared && requested != nullptr) {
            for (const auto& set : sets) {
                if (set.group == expected->chosen.group && set.core == expected->chosen.core && set.id != expected->chosen.id)
                    Require(Contains(worker, static_cast<int>(set.id)), "a queue worker may not run on the draw committer's sibling processor");
            }
        }
        if (!committerShared) {
            for (const auto& set : sets) {
                if (set.group == expected->chosen.group && set.core == expected->chosen.core)
                    Require(!Contains(worker, static_cast<int>(set.id)), "a queue worker kept a processor of the draw committer's core when sharing is off");
            }
        }
        const auto third = CpuTopology::ChooseReservedCore(sets, {expected->chosen, second->chosen}, std::nullopt);
        if (third.has_value()) {
            const int graphicsChosen = static_cast<int>(third->chosen.id);
            Require(!Contains(afterGraphics, graphicsChosen), "the graphics queue worker reserved no core: another thread of the process kept its processor");
            Require(Contains(graphics, graphicsChosen), "the graphics queue worker was not allowed its reserved processor");
            Require(Contains(graphicsFinal, graphicsChosen) && !Contains(graphicsFinal, chosen) && !Contains(graphicsFinal, finisherChosen), "a later reservation left the graphics queue worker without its own reserved processor alone");
            Require(!Contains(worker, graphicsChosen), "a queue worker may run on the processor the graphics queue worker reserved");
            const bool siblingOpen = !noGraphicsSibling;
            const bool pipelineCacheSibling = !CpuTopology::PipelineCacheSet(sets, {expected->chosen, second->chosen, third->chosen}).empty();
            for (const auto& set : sets) {
                if (set.group != third->chosen.group || set.core != third->chosen.core || set.id == third->chosen.id) continue;
                if (pipelineCacheSibling) continue;
                if (siblingOpen) Require(Contains(worker, static_cast<int>(set.id)), "a queue worker may not run on the graphics queue worker's sibling processor");
                else Require(!Contains(worker, static_cast<int>(set.id)), "APS5_NO_WORKERS_ON_GRAPHICS_QUEUE_SIBLING left a queue worker on the graphics queue worker's sibling processor");
            }
            if (graphicsFirst) {
                Require(Contains(afterGraphics, chosen), "the graphics queue worker reservation moved another thread off the committer's future core");
                Require(Contains(afterGraphics, finisherChosen), "the graphics queue worker reservation moved another thread off the finisher's future core");
            }
            std::printf("graphics queue worker reserved %d, allowed %zu; queue worker allowed %zu\n", graphicsChosen, graphicsFinal.size(), worker.size());
        }
#endif
        Require(!Contains(afterFinisher, finisherChosen), "the finisher reserved no core: another thread of the process kept its processor");
        std::printf("committer allowed %zu processors, reserved %d, others %zu; after the finisher reserved %d, committer allowed %zu, finisher %zu\n", committer.size(), chosen, after.size(), finisherChosen, committerAfterFinisher.size(), finisher.size());
    } else {
        std::printf("committer allowed %zu processors, reserved %d, others %zu\n", committer.size(), chosen, after.size());
    }
    return 0;
#endif
}
