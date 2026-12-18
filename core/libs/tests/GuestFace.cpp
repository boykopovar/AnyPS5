#include "prx/libSceFace/libSceFace.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace {

void Require(bool condition, const char* description) {
    if (condition) return;
    std::fprintf(stderr, "Face: %s\n", description);
    std::abort();
}

void RequireNotImplementedPoseRegion() {
    const std::uint64_t callsBefore = NotImplementedCalls_nid_no_patch();
    bool threw = false;
    std::string message;
    try {
        sceFaceEstimatePoseRegion();
    } catch (const std::runtime_error& error) {
        threw = true;
        message = error.what();
    }
    Require(threw, "sceFaceEstimatePoseRegion returned instead of reporting not implemented");
    Require(NotImplementedCalls_nid_no_patch() == callsBefore + 1,
        "sceFaceEstimatePoseRegion did not increment the unimplemented call counter");
    Require(message == "sceFaceEstimatePoseRegion not implemented",
        "sceFaceEstimatePoseRegion reported an unexpected error message");
}

}

int main() {
    RequireNotImplementedPoseRegion();
    RequireNotImplementedPoseRegion();
    std::puts("Face guest tests passed");
    return 0;
}
