#include "prx/libSceLibcInternal/include/LocaleLeftovers.hpp"
#include "prx/libc/include/Api.hpp"

extern "C" {

int APS5_VABI _ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(const char* first, const char* second) {
    FileStat firstStatus{};
    FileStat secondStatus{};
    const bool firstExists = stat_nid_postfix(first, &firstStatus) == 0;
    const bool secondExists = stat_nid_postfix(second, &secondStatus) == 0;
    if (!firstExists && !secondExists) return -1;
    if (!firstExists || !secondExists) return 0;
    return firstStatus.st_dev == secondStatus.st_dev && firstStatus.st_ino == secondStatus.st_ino ? 1 : 0;
}

}
