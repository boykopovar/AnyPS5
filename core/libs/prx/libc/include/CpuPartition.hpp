#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_CPUPARTITION_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_CPUPARTITION_HPP

#ifdef __linux__
#include <bitset>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <string_view>
#include <vector>

namespace CpuPartition {

using CpuMask = std::bitset<CPU_SETSIZE>;

enum class Mode { Auto, Off, Ccd, Pin, Cores };
enum class DriverThread { Worker, Committer, Other };

struct Topology {
    CpuMask allowed;
    std::vector<CpuMask> cores;
    std::vector<CpuMask> l3;
};

struct Partition {
    Mode mode = Mode::Off;
    CpuMask driver;
    CpuMask guest;
    CpuMask worker;
    CpuMask committer;
    CpuMask otherDriver;
};

std::optional<CpuMask> ParseCpuList(std::string_view list);
std::string FormatCpuList(const CpuMask& mask);
Topology ReadTopology(const std::filesystem::path& root, const CpuMask& allowed);
std::optional<Partition> Select(const Topology& topology, Mode mode,
                                std::optional<CpuMask> driver = {}, std::optional<CpuMask> guest = {});
CpuMask MapGuestMask(const CpuMask& guest, std::uint64_t requested, unsigned virtualCpus);

extern "C" bool CpuPartitionEnabled_nid_no_patch();
extern "C" bool CpuPartitionPinDriver_nid_no_patch(DriverThread thread);
extern "C" int CpuPartitionSetGuestAttributes_nid_no_patch(pthread_attr_t& attributes);
extern "C" int CpuPartitionApplyGuest_nid_no_patch(int tid, std::uint64_t requested, unsigned virtualCpus);

}
#endif

#endif
