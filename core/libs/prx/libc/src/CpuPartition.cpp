#include "prx/libc/include/CpuPartition.hpp"

#ifdef __linux__
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <memory>
#include <unistd.h>

namespace CpuPartition {

namespace {

bool ReadNumber(std::string_view& text, unsigned& number) {
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, number);
    if (parsed.ec != std::errc{}) return false;
    text.remove_prefix(parsed.ptr - text.data());
    return true;
}

std::optional<CpuMask> ReadListFile(const std::filesystem::path& path) {
    std::ifstream input(path);
    std::string line;
    if (!std::getline(input, line)) return {};
    return ParseCpuList(line);
}

std::optional<CpuMask> ReadL3(const std::filesystem::path& cache) {
    std::error_code error;
    for (std::filesystem::directory_iterator it(cache, error), end; !error && it != end; it.increment(error)) {
        if (!it->path().filename().string().starts_with("index")) continue;
        std::ifstream level(it->path() / "level");
        unsigned value = 0;
        if (level >> value && value == 3) return ReadListFile(it->path() / "shared_cpu_list");
    }
    return {};
}

void AddGroup(std::vector<CpuMask>& groups, const std::optional<CpuMask>& group, unsigned cpu) {
    if (group && group->test(cpu) && std::find(groups.begin(), groups.end(), *group) == groups.end())
        groups.push_back(*group);
}

std::vector<CpuMask> CompleteCores(const Topology& topology) {
    std::vector<CpuMask> cores;
    for (const auto& core : topology.cores) {
        if ((core & topology.allowed) != core) continue;
        const auto ambiguous = std::any_of(topology.cores.begin(), topology.cores.end(), [&](const CpuMask& other) {
            return other != core && (core & other).any();
        });
        if (!ambiguous) cores.push_back(core);
    }
    return cores;
}

CpuMask FirstCpu(const CpuMask& cpus) {
    CpuMask result;
    for (unsigned cpu = 0; cpu < cpus.size(); ++cpu) {
        if (cpus.test(cpu)) return result.set(cpu);
    }
    return result;
}

Partition PlaceThreads(Mode mode, const CpuMask& driver, const CpuMask& guest, const Topology& topology) {
    Partition result{mode, driver, guest, driver, driver, driver};
    if (mode != Mode::Pin) return result;
    std::vector<CpuMask> primaries;
    for (const auto& core : topology.cores) {
        const auto primary = FirstCpu(core & driver);
        if (primary.none()) continue;
        primaries.push_back(primary);
    }
    if (primaries.size() < 2) return result;
    result.worker = primaries[0];
    result.committer = primaries[1];
    result.otherDriver.reset();
    for (const auto& primary : primaries) result.otherDriver |= primary;
    return result;
}

std::optional<CpuMask> SelectL3(const Topology& topology, const std::vector<CpuMask>& cores) {
    if (topology.l3.size() < 2) return {};
    for (const auto& cache : topology.l3) {
        const auto domain = cache & topology.allowed;
        if (domain == topology.allowed) continue;
        unsigned fullCores = 0;
        for (const auto& core : cores) fullCores += (core & domain) == core;
        const bool shared = std::any_of(topology.cores.begin(), topology.cores.end(), [&](const CpuMask& core) {
            return (core & domain).any() && (core & topology.allowed & ~domain).any();
        });
        if (fullCores >= 2 && !shared) return domain;
    }
    return {};
}

cpu_set_t NativeMask(const CpuMask& mask) {
    cpu_set_t native;
    CPU_ZERO(&native);
    for (unsigned cpu = 0; cpu < mask.size(); ++cpu) {
        if (mask.test(cpu)) CPU_SET(cpu, &native);
    }
    return native;
}

CpuMask Allowed(int tid) {
    CpuMask mask;
    cpu_set_t native;
    CPU_ZERO(&native);
    if (sched_getaffinity(tid, sizeof(native), &native) != 0) return mask;
    for (unsigned cpu = 0; cpu < mask.size(); ++cpu) {
        if (CPU_ISSET(cpu, &native)) mask.set(cpu);
    }
    return mask;
}

int Apply(int tid, const CpuMask& mask) {
    const auto native = NativeMask(mask);
    return sched_setaffinity(tid, sizeof(native), &native) == 0 ? 0 : errno;
}

const char* ModeName(Mode mode) {
    switch (mode) {
        case Mode::Auto: return "auto";
        case Mode::Off: return "off";
        case Mode::Ccd: return "ccd";
        case Mode::Pin: return "pin";
        case Mode::Cores: return "cores";
    }
    std::abort();
}

Partition Disable(const char* reason) {
    std::fprintf(stderr, "[cpu-partition] mode=off (%s)\n", reason);
    return {};
}

bool SetDefaultAttributes(const CpuMask& guest) {
#ifdef __GLIBC__
    pthread_attr_t attributes;
    if (pthread_getattr_default_np(&attributes) != 0) return false;
    const auto cpus = NativeMask(guest);
    const bool applied = pthread_attr_setaffinity_np(&attributes, sizeof(cpus), &cpus) == 0 &&
                         pthread_setattr_default_np(&attributes) == 0;
    pthread_attr_destroy(&attributes);
    return applied;
#else
    static_cast<void>(guest);
    return false;
#endif
}

unsigned MoveExistingThreads(DIR* tasks, const CpuMask& guest) {
    unsigned failures = 0;
    while (const dirent* task = readdir(tasks)) {
        std::string_view name(task->d_name);
        unsigned tid = 0;
        if (!ReadNumber(name, tid) || !name.empty() || tid == 0) continue;
        const auto previous = Allowed(static_cast<int>(tid));
        if (previous.none()) continue;
        const auto clipped = previous & guest;
        if (previous == clipped) continue;
        const int error = Apply(static_cast<int>(tid), clipped.any() ? clipped : guest);
        if (error != 0 && error != ESRCH) ++failures;
    }
    return failures;
}

Partition Initialize() {
    const auto* configured = std::getenv("APS5_CPU_PARTITION");
    if (configured == nullptr) return {};
    const std::string_view text{configured};
    Mode mode = Mode::Auto;
    if (text == "off") return Disable("requested");
    if (text == "ccd") mode = Mode::Ccd;
    else if (text == "pin") mode = Mode::Pin;
    else if (text != "auto") return Disable("invalid APS5_CPU_PARTITION");

    const auto* driverText = std::getenv("APS5_DRIVER_CPUS");
    const auto* guestText = std::getenv("APS5_GUEST_CPUS");
    const auto driver = driverText ? ParseCpuList(driverText) : std::nullopt;
    const auto guest = guestText ? ParseCpuList(guestText) : std::nullopt;
    if ((driverText && !driver) || (guestText && !guest)) return Disable("invalid CPU list");

    const auto allowed = Allowed(getpid());
    if (allowed.none()) return Disable("cannot read launch affinity");
    const auto topology = ReadTopology("/sys/devices/system/cpu", allowed);
    const auto result = Select(topology, mode, driver, guest);
    if (!result) return Disable("no valid split of launch CPUs");
    const auto closeTasks = [](DIR* tasks) { closedir(tasks); };
    const std::unique_ptr<DIR, decltype(closeTasks)> tasks(opendir("/proc/self/task"), closeTasks);
    if (!tasks) return Disable("cannot enumerate existing threads");
    if (!SetDefaultAttributes(result->guest)) return Disable("cannot set default pthread affinity");
    const unsigned failures = MoveExistingThreads(tasks.get(), result->guest);
    std::fprintf(stderr, "[cpu-partition] mode=%s driver=%s guest=%s queue=%s committer=%s other-driver=%s existing-move-failures=%u\n",
                 ModeName(result->mode), FormatCpuList(result->driver).c_str(), FormatCpuList(result->guest).c_str(),
                 FormatCpuList(result->worker).c_str(), FormatCpuList(result->committer).c_str(),
                 FormatCpuList(result->otherDriver).c_str(), failures);
    return *result;
}

const Partition& Current() {
    static const auto partition = Initialize();
    return partition;
}

}

std::optional<CpuMask> ParseCpuList(std::string_view list) {
    if (list.empty()) return {};
    CpuMask mask;
    for (;;) {
        unsigned first = 0;
        if (!ReadNumber(list, first) || first >= mask.size()) return {};
        unsigned last = first;
        if (!list.empty() && list.front() == '-') {
            list.remove_prefix(1);
            if (!ReadNumber(list, last) || last < first || last >= mask.size()) return {};
        }
        for (unsigned cpu = first; cpu <= last; ++cpu) mask.set(cpu);
        if (list.empty()) return mask;
        if (list.front() != ',') return {};
        list.remove_prefix(1);
    }
}

std::string FormatCpuList(const CpuMask& mask) {
    std::string result;
    for (unsigned cpu = 0; cpu < mask.size(); ++cpu) {
        if (!mask.test(cpu)) continue;
        const unsigned first = cpu;
        while (cpu + 1 < mask.size() && mask.test(cpu + 1)) ++cpu;
        if (!result.empty()) result += ',';
        result += std::to_string(first);
        if (cpu != first) result += '-' + std::to_string(cpu);
    }
    return result;
}

Topology ReadTopology(const std::filesystem::path& root, const CpuMask& allowed) {
    Topology result{allowed, {}, {}};
    for (unsigned cpu = 0; cpu < allowed.size(); ++cpu) {
        if (!allowed.test(cpu)) continue;
        const auto base = root / ("cpu" + std::to_string(cpu));
        AddGroup(result.cores, ReadListFile(base / "topology/thread_siblings_list"), cpu);
        AddGroup(result.l3, ReadL3(base / "cache"), cpu);
    }
    return result;
}

std::optional<Partition> Select(const Topology& topology, Mode mode, std::optional<CpuMask> driver, std::optional<CpuMask> guest) {
    if (mode == Mode::Off) return Partition{};
    if (driver || guest) {
        const auto host = driver.value_or(topology.allowed & ~guest.value_or(CpuMask{}));
        const auto title = guest.value_or(topology.allowed & ~host);
        if (host.none() || title.none() || (host & title).any() || ((host | title) & ~topology.allowed).any()) return {};
        return PlaceThreads(mode, host, title, topology);
    }

    const auto cores = CompleteCores(topology);
    if (mode == Mode::Auto || mode == Mode::Ccd) {
        if (const auto domain = SelectL3(topology, cores))
            return PlaceThreads(Mode::Ccd, *domain, topology.allowed & ~*domain, topology);
        if (mode == Mode::Ccd) return {};
    }
    if (cores.size() < 2) return {};
    const auto reserved = cores[0] | cores[1];
    const auto remainder = topology.allowed & ~reserved;
    if (remainder.none()) return {};
    return PlaceThreads(mode == Mode::Pin ? Mode::Pin : Mode::Cores, reserved, remainder,
                        Topology{topology.allowed, {cores[0], cores[1]}, {}});
}

CpuMask MapGuestMask(const CpuMask& guest, std::uint64_t requested, unsigned virtualCpus) {
    CpuMask mapped;
    if (guest.none() || virtualCpus == 0 || virtualCpus > 64) return mapped;
    const auto all = UINT64_MAX >> (64 - virtualCpus);
    if ((requested & all) == all) return guest;
    const auto count = guest.count();
    std::vector<unsigned> cpus;
    cpus.reserve(count);
    for (unsigned cpu = 0; cpu < guest.size(); ++cpu) {
        if (guest.test(cpu)) cpus.push_back(cpu);
    }
    for (unsigned id = 0; id < virtualCpus; ++id) {
        if ((requested & (std::uint64_t{1} << id)) == 0) continue;
        const auto first = id * count / virtualCpus;
        const auto end = std::max(first + 1, (id + 1) * count / virtualCpus);
        for (auto index = first; index < end; ++index) mapped.set(cpus[index]);
    }
    return mapped;
}

bool CpuPartitionEnabled_nid_no_patch() {
    return Current().mode != Mode::Off;
}

bool CpuPartitionPinDriver_nid_no_patch(DriverThread thread) {
    const auto& config = Current();
    if (config.mode == Mode::Off) return false;
    const auto& cpus = thread == DriverThread::Worker ? config.worker :
                       thread == DriverThread::Committer ? config.committer : config.otherDriver;
    if (const int error = Apply(0, cpus); error != 0) {
        static std::atomic_flag reported;
        if (!reported.test_and_set()) std::fprintf(stderr, "[cpu-partition] pinning driver tid=%d failed: %s\n", gettid(), std::strerror(error));
    }
    return true;
}

int CpuPartitionSetGuestAttributes_nid_no_patch(pthread_attr_t& attributes) {
    const auto& config = Current();
    if (config.mode == Mode::Off) return 0;
    const auto cpus = NativeMask(config.guest);
    return pthread_attr_setaffinity_np(&attributes, sizeof(cpus), &cpus);
}

int CpuPartitionApplyGuest_nid_no_patch(int tid, std::uint64_t requested, unsigned virtualCpus) {
    const auto& config = Current();
    if (config.mode == Mode::Off || tid == 0) return 0;
    return Apply(tid, MapGuestMask(config.guest, requested, virtualCpus));
}

}
#endif
