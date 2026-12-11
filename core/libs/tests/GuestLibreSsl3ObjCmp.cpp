#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
struct Object {
    const char* shortName;
    const char* longName;
    int nid;
    int length;
    const unsigned char* data;
    int flags;
};
static_assert(sizeof(Object) == 40 && offsetof(Object, length) == 20 && offsetof(Object, data) == 24);

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::terminate();
}

int Sign(int value) {
    return value < 0 ? -1 : value > 0 ? 1 : 0;
}
}

int main() {
    const unsigned char short1[] = {0x2a, 0x86, 0x48};
    const unsigned char same1[] = {0x2a, 0x86, 0x48};
    const unsigned char low[] = {0x2a, 0x86, 0x47};
    const unsigned char high[] = {0x2a, 0x86, 0x49};
    const unsigned char tailZero[] = {0x2a, 0x86, 0x00};
    const unsigned char longer[] = {0x2a, 0x86, 0x48, 0x01};
    const unsigned char first[] = {0x01, 0xff, 0xff};
    const unsigned char second[] = {0x02, 0x00, 0x00};
    const unsigned char minByte[] = {0x00};
    const unsigned char maxByte[] = {0xff};
    const Object a{nullptr, nullptr, 0, 3, short1, 0};
    const Object b{nullptr, nullptr, 0, 3, same1, 0};
    const Object c{nullptr, nullptr, 0, 3, low, 0};
    const Object d{nullptr, nullptr, 0, 3, high, 0};
    const Object zeroTail{nullptr, nullptr, 0, 3, tailZero, 0};
    const Object e{nullptr, nullptr, 0, 4, longer, 0};
    const Object f{nullptr, nullptr, 0, 3, first, 0};
    const Object g{nullptr, nullptr, 0, 3, second, 0};
    const Object singleMin{nullptr, nullptr, 0, 1, minByte, 0};
    const Object singleMax{nullptr, nullptr, 0, 1, maxByte, 0};
    const Object emptyA{nullptr, nullptr, 0, 0, nullptr, 0};
    const Object emptyB{nullptr, nullptr, 0, 0, short1, 0};
    Require(OBJ_cmp_nid_postfix(&a, &a) == 0 && OBJ_cmp_nid_postfix(&a, &b) == 0, "equal encodings compare equal");
    Require(OBJ_cmp_nid_postfix(&a, &c) == 1 && OBJ_cmp_nid_postfix(&c, &a) == -1, "the first differing byte decides, as its difference");
    Require(OBJ_cmp_nid_postfix(&a, &d) == -1 && OBJ_cmp_nid_postfix(&d, &a) == 1, "a higher byte compares greater");
    Require(OBJ_cmp_nid_postfix(&a, &zeroTail) == 0x48 && OBJ_cmp_nid_postfix(&zeroTail, &a) == -0x48, "the signed difference of the first mismatch is preserved");
    Require(OBJ_cmp_nid_postfix(&singleMax, &singleMin) == 255 && OBJ_cmp_nid_postfix(&singleMin, &singleMax) == -255, "unsigned 0xff minus 0x00 returns the full unsigned byte range");
    Require(OBJ_cmp_nid_postfix(&a, &e) == -1 && OBJ_cmp_nid_postfix(&e, &a) == 1, "the length difference is returned before the bytes");
    Require(Sign(OBJ_cmp_nid_postfix(&f, &g)) == -1 && OBJ_cmp_nid_postfix(&f, &g) == -1, "bytes are compared as unsigned values");
    Require(OBJ_cmp_nid_postfix(&emptyA, &emptyB) == 0, "empty encodings compare equal without reading data");
    auto throws = [](const void* left, const void* right) {
        try {
            static_cast<void>(OBJ_cmp_nid_postfix(left, right));
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    auto overflows = [](const void* left, const void* right) {
        try {
            static_cast<void>(OBJ_cmp_nid_postfix(left, right));
        } catch (const std::overflow_error&) {
            return true;
        } catch (const std::exception&) {
            return false;
        }
        return false;
    };
    Require(throws(nullptr, &a) && throws(&a, nullptr), "null objects are rejected");
    const Object missing{nullptr, nullptr, 0, 3, nullptr, 0};
    const Object negative{nullptr, nullptr, 0, -1, short1, 0};
    const Object empty{nullptr, nullptr, 0, 0, nullptr, 0};
    const Object minimum{nullptr, nullptr, 0, std::numeric_limits<int>::min(), nullptr, 0};
    const Object one{nullptr, nullptr, 0, 1, short1, 0};
    Require(throws(&missing, &missing) && throws(&a, &missing) && throws(&missing, &a), "missing encoded data is rejected symmetrically");
    const Object two{nullptr, nullptr, 0, 2, short1, 0};
    Require(throws(&negative, &negative), "equal negative lengths are rejected");
    Require(!throws(&negative, &empty) && OBJ_cmp_nid_postfix(&negative, &empty) == -1 && OBJ_cmp_nid_postfix(&empty, &negative) == 1, "unequal negative lengths return the length difference");
    Require(!throws(&negative, &two) && OBJ_cmp_nid_postfix(&negative, &two) == -3 && OBJ_cmp_nid_postfix(&two, &negative) == 3, "a negative length subtracts from a positive one before any data is read");
    Require(overflows(&minimum, &one), "a length difference that overflows int is rejected");
    auto throwsKeepingErrno = [](const void* left, const void* right) {
        errno = 71;
        try {
            static_cast<void>(OBJ_cmp_nid_postfix(left, right));
        } catch (const std::invalid_argument&) {
            return errno == 71;
        } catch (const std::exception&) {
            return false;
        }
        return false;
    };
    const auto* unmapped = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    Require(throwsKeepingErrno(unmapped, &a) && throwsKeepingErrno(&a, unmapped), "unreadable objects are rejected");
    const Object unmappedData{nullptr, nullptr, 0, 3, static_cast<const unsigned char*>(unmapped), 0};
    Require(throwsKeepingErrno(&unmappedData, &a) && throwsKeepingErrno(&a, &unmappedData), "unreadable encoded data is rejected");
    std::vector<unsigned char> longData(5000, 0x5a);
    std::vector<unsigned char> sameData = longData;
    const Object longLeft{nullptr, nullptr, 0, static_cast<int>(longData.size()), longData.data(), 0};
    const Object longRight{nullptr, nullptr, 0, static_cast<int>(sameData.size()), sameData.data(), 0};
    Require(OBJ_cmp_nid_postfix(&longLeft, &longRight) == 0, "encodings longer than one chunk compare equal");
    sameData.back() = 0x00;
    Require(OBJ_cmp_nid_postfix(&longLeft, &longRight) == 0x5a && OBJ_cmp_nid_postfix(&longRight, &longLeft) == -0x5a,
        "a difference in the last chunk is found");
    return 0;
}
