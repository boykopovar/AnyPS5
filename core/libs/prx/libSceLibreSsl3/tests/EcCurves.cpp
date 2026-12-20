#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

constexpr std::uint64_t UnknownGroup = (16ull << 24) | (0xfffull << 12) | 129;

constexpr std::array<int, 40> BuiltinCurves = {
    409, 410, 411, 412, 413, 414, 415, 704, 705, 706, 707, 708, 709, 710, 711, 712, 713, 714, 715, 716,
    739, 740, 741, 742, 745, 922, 923, 924, 925, 926, 927, 928, 929, 930, 931, 932, 933, 934, 935, 936,
};

constexpr std::array<int, 50> RemovedCurves = {
    684, 685, 686, 687, 688, 689, 690, 693, 694, 695, 696, 699, 700, 701, 702, 703, 717, 718, 719, 720,
    721, 722, 723, 724, 725, 726, 727, 728, 729, 730, 731, 732, 733, 734, 735, 736, 737, 738, 743, 744,
    749, 750, 839, 840, 841, 842, 843, 844, 943, 944,
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EC curve check failed at line %u\n", location.line());
    std::abort();
}

void RequireUnknownGroup(std::source_location location = std::source_location::current()) {
    Require(ERR_get_error_nid_postfix() == UnknownGroup, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void CheckRemovedCurves() {
    for (const int nid : RemovedCurves) {
        ERR_clear_error_nid_postfix();
        Require(EC_GROUP_new_by_curve_name_nid_disambig1_nid_postfix(nid) == nullptr);
        RequireUnknownGroup();
        Require(EC_KEY_new_by_curve_name_nid_disambig1_nid_postfix(nid) == nullptr);
        RequireUnknownGroup();
    }
}

void CheckBuiltinCurves() {
    for (const int nid : BuiltinCurves) {
        ERR_clear_error_nid_postfix();
        EcGroup* const group = EC_GROUP_new_by_curve_name_nid_disambig1_nid_postfix(nid);
        Require(group != nullptr);
        EC_GROUP_free_nid_postfix(group);
        EcKey* const key = EC_KEY_new_by_curve_name_nid_disambig1_nid_postfix(nid);
        Require(key != nullptr);
        Require(EC_GROUP_get_degree_nid_postfix(EC_KEY_get0_group_nid_postfix(key)) > 0);
        EC_KEY_free_nid_postfix(key);
        Require(ERR_peek_error_nid_postfix() == 0);
    }
}

void CheckOtherNids() {
    for (const int nid : {6, 408, 691, 692, 697, 698, 937, 950, 952}) {
        ERR_clear_error_nid_postfix();
        Require(EC_GROUP_new_by_curve_name_nid_disambig1_nid_postfix(nid) == nullptr);
        RequireUnknownGroup();
        Require(EC_KEY_new_by_curve_name_nid_disambig1_nid_postfix(nid) == nullptr);
        RequireUnknownGroup();
    }
    for (const int nid : {0, -1, -415}) {
        ERR_clear_error_nid_postfix();
        Require(EC_GROUP_new_by_curve_name_nid_disambig1_nid_postfix(nid) == nullptr);
        Require(EC_KEY_new_by_curve_name_nid_disambig1_nid_postfix(nid) == nullptr);
        Require(ERR_peek_error_nid_postfix() == 0);
    }
}

}

int main() {
    CheckRemovedCurves();
    CheckBuiltinCurves();
    CheckOtherNids();
    return 0;
}
