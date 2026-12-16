#ifndef CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_SLEEPWAKE_HPP
#define CORE_LIBS_PRX_LIBKERNEL_TIME_INCLUDE_SLEEPWAKE_HPP

#include <cstdint>
#include <optional>

namespace SleepWake {

constexpr std::uint64_t MAX_WAKEABLE_NANOS = 1000000ULL;
constexpr unsigned EARLY_WAKES_PER_RUN = 8;

struct Request {
    std::uint64_t nanos;
    std::optional<std::uint64_t> observed = std::nullopt;
};

void Sleep(std::uint64_t nanos);
bool Sleep(std::uint64_t nanos, Request& request);

}

extern "C" {

void KernelWakeSleepers_nid_no_patch();
void KernelNoteGpuSubmit_nid_no_patch();

}

#endif
