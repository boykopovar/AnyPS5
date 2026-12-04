#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "prx/libSceVideoOut/include/VideoOut.hpp"

namespace {

std::uintptr_t g_expectedAddress = 0;
std::size_t g_expectedBytes = 0;
std::size_t g_hits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedAddress && bytes == g_expectedBytes) {
        ++g_hits;
    }
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::abort();
    }
}

}  // namespace

int main() {
    const ScopedHostWriteHook hook;
    VideoOutColorSpaceConversionSettings settings{};
    g_expectedAddress = reinterpret_cast<std::uintptr_t>(&settings);
    g_expectedBytes = sizeof(settings);
    g_hits = 0;
    errno = EBUSY;

    const int rc = sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion(&settings, 1.0f, 0);
    Require(rc == 0, "sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion returns 0");
    Require(g_hits == 1, "HostWrite hook called once for settings");
    Require(errno == EBUSY, "errno preserved across HostWrite");

    bool threwOnNull = false;
    try {
        (void)sceVideoOutColorSpaceConversionSettingsSetSdrToHdrConversion(nullptr, 1.0f, 0);
    } catch (const std::runtime_error&) {
        threwOnNull = true;
    }
    Require(threwOnNull, "nullptr settings throws");

    return 0;
}
