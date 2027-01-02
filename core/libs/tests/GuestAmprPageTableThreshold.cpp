#include "prx/libSceAmpr/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestErrno.hpp"

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <source_location>

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "Page table pool threshold check failed at line %u\n", location.line());
    std::abort();
}

static void Check(int (APS5_VABI* set)(int)) {
    for (const int threshold : {0, 1, 80, 1000, 9826, 9827}) {
        *__error_nid_postfix() = 0;
        Require(set(threshold) == 0);
        Require(*__error_nid_postfix() == 0);
    }
    for (const int threshold : {9828, 10000, INT_MAX, -1, INT_MIN}) {
        *__error_nid_postfix() = 0;
        Require(set(threshold) == static_cast<int>(0x80020016));
        Require(*__error_nid_postfix() == 22);
    }
}

int main() {
    Check(sceKernelMapperSetPageTablePoolOccupancyNotificationThreshold);
    Check(sceAmprAmmSetPageTablePoolOccupancyNotificationThreshold);
    return 0;
}
