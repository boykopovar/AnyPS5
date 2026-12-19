#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <cstdint>
#include <limits>

namespace {

constexpr KernelClockid GuestClockProf = 2;
constexpr std::int64_t NanosPerSecond = 1000000000LL;
constexpr std::int64_t NanosPerMicrosecond = 1000LL;
constexpr std::int64_t MicrosPerSecond = 1000000LL;

}

extern "C" std::int64_t APS5_VABI clock_nid_disambig1_nid_postfix() {
    int* const guestError = __error_nid_postfix();
    const int savedGuestError = *guestError;
    const int savedHostError = errno;
    KernelTimespec time{};
    if (sceKernelClockGettime(GuestClockProf, &time) != 0) return -1;
    *guestError = savedGuestError;
    errno = savedHostError;
    if (time.tv_sec < 0 || time.tv_nsec < 0 || time.tv_nsec >= NanosPerSecond) return -1;
    const std::int64_t remainderMicros = time.tv_nsec / NanosPerMicrosecond;
    constexpr std::int64_t maxSeconds = std::numeric_limits<std::int64_t>::max() / MicrosPerSecond;
    constexpr std::int64_t maxRemainder = std::numeric_limits<std::int64_t>::max() % MicrosPerSecond;
    if (time.tv_sec > maxSeconds || (time.tv_sec == maxSeconds && remainderMicros > maxRemainder)) return -1;
    return time.tv_sec * MicrosPerSecond + remainderMicros;
}
