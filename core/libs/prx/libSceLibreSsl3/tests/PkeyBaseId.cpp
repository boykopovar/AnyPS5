#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
            std::fprintf(stderr, "LibreSSL3 EVP_PKEY checks failed at line %u\n", location.line());
    std::abort();
}

int BaseId(std::int32_t type) {
    LibreSsl3EvpPkey key{};
    key.type = type;
    key.references = 1;
    return EVP_PKEY_base_id_nid_postfix(&key);
}

int Type(int type) {
    return EVP_PKEY_type_nid_disambig1_nid_postfix(type);
}

void CheckType() {
    Require(Type(912) == 912);
    Require(Type(950) == 950);
    Require(Type(952) == 952);
    Require(Type(6) == 6);
    Require(Type(19) == 6);
    Require(Type(67) == 116);
    Require(Type(70) == 116);
    Require(Type(28) == 28);
    Require(Type(408) == 408);
    Require(Type(855) == 855);
    Require(Type(894) == 894);
    for (const int gost : {811, 812, 813, 815, 946, 947}) Require(Type(gost) == 0);
    Require(Type(0) == 0);
    Require(Type(-1) == 0);
    Require(Type(std::numeric_limits<int>::min()) == 0);
    Require(Type(std::numeric_limits<int>::max()) == 0);
    for (int type = -1000; type <= 5000; ++type) Require(Type(type) == BaseId(type));
}

int Id(std::int32_t type) {
    LibreSsl3EvpPkey key{};
    key.type = type;
    key.references = 1;
    return EVP_PKEY_id_nid_disambig1_nid_postfix(&key);
}

}

int main() {
    CheckType();
    Require(BaseId(6) == 6);
    Require(BaseId(19) == 6);
    Require(BaseId(912) == 912);
    Require(BaseId(116) == 116);
    Require(BaseId(67) == 116);
    Require(BaseId(66) == 116);
    Require(BaseId(113) == 116);
    Require(BaseId(70) == 116);
    Require(BaseId(28) == 28);
    Require(BaseId(408) == 408);
    Require(BaseId(855) == 855);
    Require(BaseId(894) == 894);
    Require(BaseId(950) == 950);
    Require(BaseId(952) == 952);
    Require(BaseId(0) == 0);
    Require(BaseId(811) == 0);
    Require(BaseId(-1) == 0);
    errno = EINVAL;
    bool rejected = false;
    try {
        EVP_PKEY_base_id_nid_postfix(reinterpret_cast<const LibreSsl3EvpPkey*>(std::uintptr_t{0x10}));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Require(rejected && errno == EINVAL);

    Require(Id(6) == 6);
    Require(Id(19) == 19);
    Require(Id(116) == 116);
    Require(Id(0) == 0);
    Require(Id(811) == 811);
    Require(Id(-1) == -1);

    rejected = false;
    try {
        EVP_PKEY_id_nid_disambig1_nid_postfix(nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected);

    errno = EINVAL;
    rejected = false;
    try {
        EVP_PKEY_id_nid_disambig1_nid_postfix(reinterpret_cast<const LibreSsl3EvpPkey*>(std::uintptr_t{0x10}));
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Require(rejected && errno == EINVAL);
}
