#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/WorkerAffinity.hpp"
#include "prx/libc/include/CpuTopology.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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

std::vector<int> ProcessDefault() {
    using GetDefault = BOOL(WINAPI*)(HANDLE, PULONG, ULONG, PULONG);
    static const auto getDefault = Kernel32<GetDefault>("GetProcessDefaultCpuSets");
    Require(getDefault != nullptr, "GetProcessDefaultCpuSets is unavailable");
    ULONG count = 0;
    getDefault(GetCurrentProcess(), nullptr, 0, &count);
    std::vector<int> ids;
    if (count == 0) return ids;
    std::vector<ULONG> selected(count);
    Require(getDefault(GetCurrentProcess(), selected.data(), count, &count) != 0, "GetProcessDefaultCpuSets failed");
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

std::vector<int> ProcessDefault() {
    return {};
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

bool SameCpus(std::vector<int> left, std::vector<int> right) {
    std::sort(left.begin(), left.end());
    std::sort(right.begin(), right.end());
    return left == right;
}

void PrintCpus(const char* name, const std::vector<int>& cpus) {
    std::fprintf(stderr, "%s:", name);
    for (const auto cpu : cpus) std::fprintf(stderr, " %d", cpu);
    std::fputc('\n', stderr);
}

struct ReservedCore {
    std::vector<int> cpus;
    bool possible = true;
};

ReservedCore ReserveCore(void (*reserve)(), const std::vector<CpuTopology::CpuSet>& taken) {
    constexpr int attempts = 100;
    ReservedCore result;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        const auto defaultBefore = ProcessDefault();
        reserve();
        result.cpus = ReservedThreadSelection();
        if (!result.cpus.empty()) break;
        if (!SameCpus(ProcessDefault(), defaultBefore)) break;
        result.possible = CpuTopology::ChooseReservedCore(Sets(), taken, std::nullopt).has_value();
        if (!result.possible) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return result;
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
    ClearVariable("APS5_WORKER_AFFINITY_MASK");
    SetVariable("APS5_NO_WORKER_AFFINITY", "1");
    if (argc > 1) SetVariable("APS5_COMMITTER_CPU", argv[1]);
    else ClearVariable("APS5_COMMITTER_CPU");
    const auto sets = Sets();
    const char* requested = argc > 1 ? argv[1] : nullptr;
    const auto expected = CpuTopology::ChooseReservedCore(sets, {}, requested != nullptr ? std::optional<unsigned>(static_cast<unsigned>(std::strtoul(requested, nullptr, 10))) : std::nullopt);
    if (!expected.has_value()) {
        std::puts("this host reserves no committer core");
        return 77;
    }
    const auto before = Allowed();
    Require(before.size() >= 2, "the process may run on fewer than two processors");
    const auto narrowSecond = CpuTopology::ChooseReservedCore(sets, {expected->chosen}, std::nullopt);
    int keptCpu = -1;
    for (const auto& set : sets) {
        if (set.group == expected->chosen.group && set.core == expected->chosen.core) continue;
        if (narrowSecond.has_value() && set.group == narrowSecond->chosen.group && set.core == narrowSecond->chosen.core) continue;
        if (Contains(before, static_cast<int>(set.id))) {
            keptCpu = static_cast<int>(set.id);
            break;
        }
    }
    Require(keptCpu >= 0, "the process may run on no processor outside the reserved cores");
    const std::vector<int> narrowPin{static_cast<int>(expected->chosen.id), keptCpu};
    std::promise<void> narrowPinned;
    std::promise<void> narrowRelease;
    std::vector<int> narrow;
    std::thread narrowThread([&] {
#ifdef _WIN32
        using SetSelected = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);
        static const auto setSelected = Kernel32<SetSelected>("SetThreadSelectedCpuSets");
        Require(setSelected != nullptr, "SetThreadSelectedCpuSets is unavailable");
        std::vector<ULONG> ids;
        for (const auto cpu : narrowPin) ids.push_back(static_cast<ULONG>(cpu));
        Require(setSelected(GetCurrentThread(), ids.data(), static_cast<ULONG>(ids.size())) != 0, "SetThreadSelectedCpuSets of the narrow thread failed");
#else
        cpu_set_t set;
        CPU_ZERO(&set);
        for (const auto cpu : narrowPin) CPU_SET(cpu, &set);
        Require(sched_setaffinity(0, sizeof(set), &set) == 0, "sched_setaffinity of the narrow thread failed");
#endif
        narrowPinned.set_value();
        narrowRelease.get_future().wait();
        narrow = ReservedThreadSelection();
    });
    narrowPinned.get_future().wait();
    ReservedCore committerReservation;
    std::vector<int> committerAfterFinisher;
    std::promise<void> reserved;
    std::promise<void> finisherReserved;
    std::thread thread([&] {
        committerReservation = ReserveCore(AgcDriver::DriverDetail::ReserveCommitterCore, {});
        reserved.set_value();
        finisherReserved.get_future().wait();
        committerAfterFinisher = ReservedThreadSelection();
    });
    reserved.get_future().wait();
    const auto& committer = committerReservation.cpus;
    const auto after = Allowed();
    std::vector<CpuTopology::CpuSet> taken;
    for (const auto& set : sets) {
        if (committer.size() == 1 && static_cast<int>(set.id) == committer.front()) taken.push_back(set);
    }
    ReservedCore finisherReservation;
    std::thread finisherThread([&] { finisherReservation = ReserveCore(AgcDriver::DriverDetail::ReserveFinisherCore, taken); });
    finisherThread.join();
    const auto& finisher = finisherReservation.cpus;
    const auto afterFinisher = Allowed();
    finisherReserved.set_value();
    thread.join();
    narrowRelease.set_value();
    narrowThread.join();
    std::vector<int> narrowExpected;
    for (const auto cpu : narrowPin) {
        if (Contains(afterFinisher, cpu)) narrowExpected.push_back(cpu);
    }
    if (narrowExpected.empty()) narrowExpected = afterFinisher;
    const bool narrowKept = SameCpus(narrow, narrowExpected);
    if (!narrowKept) {
        PrintCpus("narrow thread pinned to", narrowPin);
        PrintCpus("narrow thread after the reservations", narrow);
        PrintCpus("expected after the reservations", narrowExpected);
    }
    Require(narrowKept, "a reservation widened a thread pinned to fewer processors instead of keeping its processors that stay unreserved");
#ifdef _WIN32
    static_cast<void>(before);
    if (requested == nullptr && committer.empty() && !committerReservation.possible) {
        std::puts("this host reserves no committer core");
        return 77;
    }
    Require(committer.size() == 1, "the committer does not select its reserved CPU set alone");
    const int chosen = committer.front();
    const auto committerCore = std::ranges::find(sets, static_cast<std::uint32_t>(chosen), &CpuTopology::CpuSet::id);
    Require(committerCore != sets.end(), "the committer selects an unknown CPU set");
    if (requested != nullptr)
        Require(chosen == static_cast<int>(expected->chosen.id), "an explicit APS5_COMMITTER_CPU did not select the requested CPU set");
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
    if (finisherReservation.possible || !finisher.empty()) {
        const auto own = std::ranges::find_if(finisher, [&](int id) { return !Contains(afterFinisher, id); });
        Require(own != finisher.end(), "the finisher does not select a CPU set of its own");
        const int finisherChosen = *own;
        const auto finisherCore = std::ranges::find(sets, static_cast<std::uint32_t>(finisherChosen), &CpuTopology::CpuSet::id);
        Require(finisherCore != sets.end(), "the finisher selects an unknown CPU set");
        Require(!onCoreOf(finisher, *committerCore), "the finisher selected the committer's physical core");
        Require(!onCoreOf(afterFinisher, *finisherCore), "another thread of the process kept a processor of the finisher's core");
#else
    const auto second = CpuTopology::ChooseReservedCore(sets, {expected->chosen}, std::nullopt);
    if (second.has_value()) {
        const int finisherChosen = static_cast<int>(second->chosen.id);
        Require(Contains(finisher, finisherChosen) && !Contains(finisher, chosen), "the finisher is not allowed its own reserved processor alone among the reserved ones");
        Require(!Contains(committerAfterFinisher, finisherChosen), "the committer kept the processor the finisher reserved after it");
        Require(Contains(committerAfterFinisher, chosen), "the finisher reservation took the committer off its reserved processor");
#endif
        Require(!Contains(afterFinisher, finisherChosen), "the finisher reserved no core: another thread of the process kept its processor");
        std::printf("committer allowed %zu processors, reserved %d, others %zu; after the finisher reserved %d, committer allowed %zu, finisher %zu\n", committer.size(), chosen, after.size(), finisherChosen, committerAfterFinisher.size(), finisher.size());
    } else {
        std::printf("committer allowed %zu processors, reserved %d, others %zu\n", committer.size(), chosen, after.size());
    }
    return 0;
#endif
}
