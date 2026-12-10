#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <algorithm>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <fstream>
#endif

namespace AgcDriver {

namespace {

#if defined(__linux__)
std::optional<std::uint64_t> readNumber(const std::string& path) {
    std::ifstream file(path);
    std::uint64_t value = 0;
    if (!(file >> value)) return std::nullopt;
    return value;
}

std::optional<std::uint64_t> cgroupHeadroom() {
    std::ifstream cgroups("/proc/self/cgroup");
    std::string line;
    while (std::getline(cgroups, line)) {
        if (line.rfind("0::", 0) != 0) continue;
        std::ifstream mounts("/proc/self/mountinfo");
        return MountedCgroupHeadroom(mounts, line.substr(3), readNumber);
    }
    return std::nullopt;
}
#endif

#ifdef _WIN32
std::optional<std::uint64_t> jobCompileHeadroom() {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION job{};
    if (::QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &job, sizeof(job), nullptr) == 0) return std::nullopt;
    const auto limits = job.BasicLimitInformation.LimitFlags;
    const auto left = [](std::uint64_t limit, std::uint64_t used) { return limit - std::min(limit, used); };
    std::optional<std::uint64_t> headroom;
    if ((limits & JOB_OBJECT_LIMIT_PROCESS_MEMORY) != 0) {
        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb = sizeof(counters);
        if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) == 0) return 0;
        headroom = left(job.ProcessMemoryLimit, counters.PrivateUsage);
    }
    if ((limits & JOB_OBJECT_LIMIT_JOB_MEMORY) != 0) {
        constexpr auto JobObjectMemoryUsageInformation = static_cast<JOBOBJECTINFOCLASS>(28);
        struct JobMemoryUsage {
            std::uint64_t committed;
            std::uint64_t peak;
        } usage{};
        const auto committed = ::QueryInformationJobObject(nullptr, JobObjectMemoryUsageInformation, &usage, sizeof(usage), nullptr) != 0 ? usage.committed : job.PeakJobMemoryUsed;
        const auto jobRoom = left(job.JobMemoryLimit, committed);
        headroom = headroom ? std::min(*headroom, jobRoom) : jobRoom;
    }
    return headroom;
}
#else
std::optional<std::uint64_t> jobCompileHeadroom() { return std::nullopt; }
#endif

std::string mountPath(const std::string& escaped) {
    std::string result;
    const auto octalDigit = [](char digit) { return digit >= '0' && digit <= '7'; };
    for (std::size_t i = 0; i < escaped.size(); ++i) {
        if (escaped[i] == '\\' && i + 3 < escaped.size() && octalDigit(escaped[i + 1]) && octalDigit(escaped[i + 2]) && octalDigit(escaped[i + 3])) {
            result += static_cast<char>((escaped[i + 1] - '0') * 64 + (escaped[i + 2] - '0') * 8 + escaped[i + 3] - '0');
            i += 3;
        } else {
            result += escaped[i];
        }
    }
    return result;
}

}

std::optional<std::uint64_t> CgroupHeadroom(const std::string& root, std::string leaf, const std::function<std::optional<std::uint64_t>(const std::string&)>& readNumber) {
    if (!leaf.starts_with('/') || leaf.ends_with("/..") || leaf.find("/../") != std::string::npos) leaf.clear();
    std::optional<std::uint64_t> lowest;
    for (;;) {
        while (!leaf.empty() && leaf.back() == '/') leaf.pop_back();
        const auto directory = root + leaf;
        const auto limit = readNumber(directory + "/memory.max");
        const auto used = readNumber(directory + "/memory.current");
        if (limit && used) {
            const auto room = *limit > *used ? *limit - *used : 0;
            lowest = lowest ? std::min(*lowest, room) : room;
        }
        if (leaf.empty()) return lowest;
        leaf.resize(leaf.rfind('/'));
    }
}

std::optional<std::uint64_t> MountedCgroupHeadroom(std::istream& mounts, const std::string& leaf, const std::function<std::optional<std::uint64_t>(const std::string&)>& readNumber) {
    bool matchedMount = false;
    bool inheritedMount = false;
    std::optional<std::uint64_t> headroom;
    std::string line;
    while (std::getline(mounts, line)) {
        if (line.find(" - cgroup2 ") == std::string::npos) continue;
        std::istringstream fields(line);
        std::string ignored, root, mount;
        if (!(fields >> ignored >> ignored >> ignored >> root >> mount)) continue;
        root = mountPath(root);
        const bool inherited = root == "/.." || root.starts_with("/../");
        inheritedMount |= inherited;
        std::string relative;
        if (root == "/") relative = leaf;
        else if (leaf.starts_with(root + '/')) relative = leaf.substr(root.size());
        else if (leaf != root && (inherited || leaf != "/")) continue;
        if (relative.ends_with("/..") || relative.find("/../") != std::string::npos) continue;
        matchedMount = true;
        if (const auto room = CgroupHeadroom(mountPath(mount), std::move(relative), readNumber)) headroom = headroom ? std::min(*headroom, *room) : *room;
    }
    if (inheritedMount && !matchedMount) return 0;
    return headroom;
}

std::optional<std::uint64_t> HostCompileHeadroom() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (::GlobalMemoryStatusEx(&status) == 0) return std::nullopt;
    PERFORMANCE_INFORMATION performance{};
    if (::K32GetPerformanceInfo(&performance, sizeof(performance)) == 0) return status.ullAvailPhys;
    const auto commit = performance.CommitLimit - std::min(performance.CommitLimit, performance.CommitTotal);
    return std::min<std::uint64_t>(status.ullAvailPhys, static_cast<std::uint64_t>(commit) * performance.PageSize);
#elif defined(__linux__)
    std::ifstream meminfo("/proc/meminfo");
    std::string name;
    std::uint64_t kilobytes = 0;
    std::optional<std::uint64_t> headroom;
    while (meminfo >> name >> kilobytes) {
        if (name == "MemAvailable:") {
            headroom = kilobytes * 1024u;
            break;
        }
        meminfo.ignore(64, '\n');
    }
    if (const auto group = cgroupHeadroom()) headroom = headroom ? std::min(*headroom, *group) : *group;
    return headroom;
#else
    return std::nullopt;
#endif
}

CompileMemory& PipelineCompileMemory(CompileMemory* override) {
    if (override != nullptr) return *override;
    static CompileMemory memory(HostCompileHeadroom, std::chrono::milliseconds(500), CompileReserveFor(std::getenv("APS5_COMPILE_RESERVE_MB")), jobCompileHeadroom);
    return memory;
}

}
