#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_READBACKRINGS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_READBACKRINGS_HPP

#include <cstdint>

namespace AgcDriver::Graphics::ReadbackRings {

enum class Decision { Trap, Store };

struct Totals {
    std::uint64_t resolves = 0;
    std::uint64_t promoted = 0;
    std::uint64_t demoted = 0;
    std::uint64_t eagerStores = 0;
    std::uint64_t probes = 0;
    std::uint64_t tracked = 0;
};

bool Enabled();
Decision AtLabel(std::uint64_t begin, std::uint64_t end, bool alreadyTrapped, std::uint64_t flip);
void Hit(std::uint64_t begin, std::uint64_t end, std::uint64_t flip, bool read = true);
void Stored(std::uint64_t begin, std::uint64_t end);
void Rearm(std::uint64_t begin, std::uint64_t end, std::uint64_t flip);
void StillTrapped(std::uint64_t begin, std::uint64_t end, std::uint64_t flip);
void Disarm(std::uint64_t begin, std::uint64_t end);
bool Promoted(std::uint64_t begin, std::uint64_t end);
Totals Counts();
void ReportProfile();
void SetProbeIntervalForTests(std::uint32_t stores);
void ResetForTests();

}

#endif
