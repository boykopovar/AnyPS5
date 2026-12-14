#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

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
    auto faults = [](const void* left, const void* right) {
        errno = 71;
        try {
            static_cast<void>(OBJ_cmp_nid_postfix(left, right));
        } catch (const std::runtime_error& error) {
            return std::strstr(error.what(), "called with an input the console module faults on") != nullptr && errno == 71;
        } catch (const std::exception&) {
            return false;
        }
        return false;
    };
    const auto* unmapped = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    Require(faults(unmapped, &a) && faults(&a, unmapped), "an unreadable object faults");
    const Object unmappedData{nullptr, nullptr, 0, 3, static_cast<const unsigned char*>(unmapped), 0};
    Require(faults(&unmappedData, &a) && faults(&a, &unmappedData), "unreadable encoded data faults");
    std::vector<unsigned char> longData(5000, 0x5a);
    std::vector<unsigned char> sameData = longData;
    const Object longLeft{nullptr, nullptr, 0, static_cast<int>(longData.size()), longData.data(), 0};
    const Object longRight{nullptr, nullptr, 0, static_cast<int>(sameData.size()), sameData.data(), 0};
    Require(OBJ_cmp_nid_postfix(&longLeft, &longRight) == 0, "long encodings compare equal");
    sameData.back() = 0x00;
    Require(OBJ_cmp_nid_postfix(&longLeft, &longRight) == 0x5a && OBJ_cmp_nid_postfix(&longRight, &longLeft) == -0x5a,
        "a difference at the end of a long encoding is found");
    {
#ifdef _WIN32
        const std::size_t pageSize = 4096;
        auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4 * pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(pages != nullptr, "reserve the comparison pages");
#else
        const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
        void* mapping = mmap(nullptr, 4 * pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED, "map the comparison pages");
        auto* pages = static_cast<unsigned char*>(mapping);
#endif
        pages[pageSize - 1] = 'a';
        pages[3 * pageSize - 1] = 'b';
#ifdef _WIN32
        DWORD oldProtect = 0;
        Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "protect the first guard page");
        Require(VirtualProtect(pages + 3 * pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "protect the second guard page");
#else
        Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0, "protect the first guard page");
        Require(mprotect(pages + 3 * pageSize, pageSize, PROT_NONE) == 0, "protect the second guard page");
#endif
        const Object leftTail{nullptr, nullptr, 0, 2, pages + pageSize - 1, 0};
        const Object rightTail{nullptr, nullptr, 0, 2, pages + 3 * pageSize - 1, 0};
        Require(OBJ_cmp_nid_postfix(&leftTail, &rightTail) == 'a' - 'b', "the first difference stops the comparison before unreadable bytes");
#ifdef _WIN32
        VirtualFree(pages, 0, MEM_RELEASE);
#else
        munmap(mapping, 4 * pageSize);
#endif
    }
    return 0;
}
