#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 ECDSA_size check failed at line %u\n", location.line());
    std::abort();
}

struct Curve {
    int nid;
    int size;
    int parentSize;
};

constexpr std::array<Curve, 11> Curves{{
    {409, 56, 56}, {415, 72, 72}, {711, 56, 56}, {712, 64, 66}, {713, 64, 64}, {714, 72, 72},
    {715, 104, 104}, {716, 139, 141}, {928, 72, 72}, {932, 104, 104}, {934, 137, 137}
}};

void CheckSizes() {
    for (const Curve& curve : Curves) {
        EcKey* const key = EC_KEY_new_by_curve_name_nid_postfix(curve.nid);
        Require(key != nullptr);
        Require(ECDSA_size_nid_postfix(key) == curve.parentSize);
        Require(ECDSA_size_nid_disambig1_nid_postfix(key) == curve.size);
        EC_KEY_free_nid_postfix(key);
    }
    EcKey* const bare = EC_KEY_new_nid_postfix();
    Require(bare != nullptr);
    Require(ECDSA_size_nid_disambig1_nid_postfix(bare) == 0);
    EC_KEY_free_nid_postfix(bare);
}

void CheckSignaturesFit(int nid) {
    EcKey* const key = EC_KEY_new_by_curve_name_nid_postfix(nid);
    Require(key != nullptr && EC_KEY_generate_key_nid_postfix(key) == 1);
    const int size = ECDSA_size_nid_disambig1_nid_postfix(key);
    Require(size > 0);
    for (int round = 0; round < 16; ++round) {
        std::array<unsigned char, 64> digest{};
        for (std::size_t index = 0; index < digest.size(); ++index) digest[index] = static_cast<unsigned char>(index * 7 + round * 13 + 1);
        std::vector<unsigned char> signature(static_cast<std::size_t>(size) + 16, 0xA5);
        unsigned int length = 0;
        Require(ECDSA_sign_nid_postfix(0, digest.data(), static_cast<int>(digest.size()), signature.data(), &length, key) == 1);
        Require(length > 0 && length <= static_cast<unsigned int>(size));
        Require(std::all_of(signature.begin() + size, signature.end(), [](unsigned char byte) { return byte == 0xA5; }));
        Require(ECDSA_verify_nid_postfix(0, digest.data(), static_cast<int>(digest.size()), signature.data(), static_cast<int>(length), key) == 1);
    }
    EC_KEY_free_nid_postfix(key);
}

}

int main() {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());
    CheckSizes();
    CheckSignaturesFit(716);
    CheckSignaturesFit(712);
    return 0;
}
