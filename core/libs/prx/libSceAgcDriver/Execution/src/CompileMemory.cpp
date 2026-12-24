#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <fstream>
#include <iterator>
#include <unistd.h>
#endif

namespace AgcDriver {

namespace {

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

#ifndef _WIN32
std::optional<std::uint64_t> ReadNumberAfter(const std::string& path, std::string_view label) {
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.starts_with(label)) continue;
        const auto value = line.find_first_of("0123456789", label.size());
        if (value == std::string::npos) return std::nullopt;
        return std::strtoull(line.c_str() + value, nullptr, 10);
    }
    return std::nullopt;
}

struct CgroupRoom {
    bool hidden = false;
    std::optional<std::uint64_t> room;
};

CgroupRoom CgroupHeadroom() {
    const auto cgroup = [] {
        std::ifstream file("/proc/self/cgroup");
        std::string line;
        while (std::getline(file, line)) if (line.starts_with("0::")) return std::optional<std::string>{line.substr(3)};
        return std::optional<std::string>{};
    }();
    if (!cgroup.has_value()) return {};
    auto mounts = [] {
        std::ifstream file("/proc/self/mountinfo");
        const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        return Cgroup2MountsIn(text);
    }();
    if (mounts.empty()) mounts.push_back(CgroupMount{"/sys/fs/cgroup", "/"});
    const auto mount = Cgroup2MountFor(mounts, *cgroup);
    if (!mount.has_value()) return {true, std::nullopt};
    return {false, CgroupHeadroomUnder(mount->mountPoint, *CgroupPathUnderMount(*cgroup, mount->root), [](const std::string& path) -> std::optional<std::string> {
        std::ifstream file(path);
        std::string text;
        if (!(file >> text)) return std::nullopt;
        return text;
    })};
}
#endif

}

std::uint64_t InstalledHostMemory() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    return ::GlobalMemoryStatusEx(&status) != 0 ? static_cast<std::uint64_t>(status.ullTotalPhys) : 0u;
#else
    const auto pages = ::sysconf(_SC_PHYS_PAGES);
    const auto pageSize = ::sysconf(_SC_PAGESIZE);
    return pages > 0 && pageSize > 0 ? static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(pageSize) : 0u;
#endif
}

std::optional<std::uint64_t> HostCompileHeadroom() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) == 0) return std::nullopt;
    return std::min(static_cast<std::uint64_t>(status.ullAvailPageFile), static_cast<std::uint64_t>(status.ullAvailPhys));
#else
    auto headroom = ReadNumberAfter("/proc/meminfo", "MemAvailable:");
    if (headroom.has_value()) *headroom *= 1024u;
    const auto cgroup = CgroupHeadroom();
    if (cgroup.hidden) return std::nullopt;
    if (cgroup.room.has_value()) headroom = headroom.has_value() ? std::min(*headroom, *cgroup.room) : *cgroup.room;
    return headroom;
#endif
}

std::uint64_t ConfiguredCompileReserve() {
    static const std::uint64_t reserve = CompileReserveFor(InstalledHostMemory(), std::getenv("APS5_COMPILE_RESERVE_MB"));
    return reserve;
}

CompileMemory& PipelineCompileMemory(CompileMemory* override) {
    if (override != nullptr) return *override;
    static CompileMemory memory(HostCompileHeadroom, std::chrono::milliseconds(500), ConfiguredCompileReserve(), jobCompileHeadroom);
    return memory;
}

}
