#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <algorithm>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#endif
#if defined(__linux__)
#include <fstream>
#include <string>
#endif

namespace AgcDriver {

CompileBudget& BackgroundCompileBudget() {
    static CompileBudget budget(BackgroundCompileLimitFor(std::getenv("APS5_BACKGROUND_COMPILE_KIB")), BackgroundCompileBuildsFor(std::getenv("APS5_BACKGROUND_COMPILE_BUILDS"), std::thread::hardware_concurrency()));
    return budget;
}

namespace {

#if defined(__linux__)
std::optional<std::uint64_t> cgroupHeadroom() {
    std::ifstream cgroups("/proc/self/cgroup");
    std::string line;
    while (std::getline(cgroups, line)) {
        if (line.rfind("0::", 0) != 0) continue;
        return CgroupHeadroomUnder("/sys/fs/cgroup", line.substr(3), [](const std::string& path) -> std::optional<std::string> {
            std::ifstream file(path);
            std::string text;
            if (!(file >> text)) return std::nullopt;
            return text;
        });
    }
    return std::nullopt;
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
    if (!headroom) return std::nullopt;
    if (const auto group = cgroupHeadroom()) headroom = std::min(*headroom, *group);
    return headroom;
#else
    return std::nullopt;
#endif
}

}
