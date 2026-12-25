#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MEMORYTYPES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_MEMORYTYPES_HPP

#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace AgcDriver::MemoryTypes {

struct TypedPiece {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::uint64_t physical = 0;
    int type = 0;
};

std::vector<TypedPiece> Of(std::uint64_t address, std::size_t bytes);

struct TypeTotal {
    int type = 0;
    std::uint64_t allocated = 0;
    std::uint64_t cpu = 0;
    std::uint64_t gpu = 0;
    std::uint64_t both = 0;
    std::uint64_t cpuAfterGpu = 0;
    std::uint64_t unproven = 0;
    std::uint64_t gpuOnly = 0;
};

struct Summary {
    std::vector<TypeTotal> types;
    std::uint64_t outsideCpu = 0;
    std::uint64_t outsideGpu = 0;
    std::uint64_t outsideUnproven = 0;
    bool incomplete = false;
};

using Lookup = std::function<std::vector<TypedPiece>(std::uint64_t address, std::size_t bytes)>;
using Allocated = std::function<std::vector<std::pair<int, std::uint64_t>>()>;

std::vector<std::pair<int, std::uint64_t>> AllocatedByType();
void Note(GuestMemory::WriterSource source, std::uint64_t address, std::size_t bytes) noexcept;
void Forget();
Summary Summarize(const Lookup& lookup, const Allocated& allocated);
Summary Summarize();
std::string Format(const Summary& summary);
bool Report(const Lookup& lookup, const Allocated& allocated) noexcept;
bool Traced();
void Install();
void ReportPeriodically();

}

#endif
