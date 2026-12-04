#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <algorithm>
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
        return CgroupHeadroom("/sys/fs/cgroup", line.substr(3), readNumber);
    }
    return std::nullopt;
}
#endif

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

std::optional<std::uint64_t> HostCompileHeadroom() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (::GlobalMemoryStatusEx(&status) == 0) return std::nullopt;
    auto headroom = std::min<std::uint64_t>(status.ullAvailPageFile, status.ullAvailPhys);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION job{};
    const DWORD limits = ::QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &job, sizeof(job), nullptr) != 0 ? job.BasicLimitInformation.LimitFlags : 0;
    if ((limits & (JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_JOB_MEMORY)) == 0) return headroom;
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) == 0) return std::nullopt;
    const auto left = [&](std::uint64_t limit) { return limit > counters.PrivateUsage ? limit - counters.PrivateUsage : 0; };
    if ((limits & JOB_OBJECT_LIMIT_PROCESS_MEMORY) != 0) headroom = std::min(headroom, left(job.ProcessMemoryLimit));
    if ((limits & JOB_OBJECT_LIMIT_JOB_MEMORY) != 0) headroom = std::min(headroom, left(job.JobMemoryLimit));
    return headroom;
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

CompileMemory& PipelineCompileMemory() {
    static CompileMemory memory(HostCompileHeadroom, std::chrono::milliseconds(500), CompileReserveFor(std::getenv("APS5_COMPILE_RESERVE_MB")));
    return memory;
}

}
