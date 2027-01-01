#include "prx/libSceLibcInternal/include/LocaleLeftovers.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/File/include/NativeStat.hpp"

namespace {

bool Identify(const char* path, File::FileIdentity& identity) {
    FileStat status{};
    return stat_nid_postfix(path, &status) == 0 && GuestPathIdentity_nid_no_patch(path, &identity);
}

}

extern "C" {

int APS5_VABI _ZNSt10filesystem11_EquivalentEPKcS1__nid_postfix(const char* first, const char* second) {
    File::FileIdentity firstIdentity{};
    File::FileIdentity secondIdentity{};
    const bool firstExists = Identify(first, firstIdentity);
    const bool secondExists = Identify(second, secondIdentity);
    if (!firstExists && !secondExists) return -1;
    if (!firstExists || !secondExists) return 0;
    return firstIdentity == secondIdentity ? 1 : 0;
}

}
