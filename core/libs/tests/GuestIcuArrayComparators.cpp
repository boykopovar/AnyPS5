#include "prx/libSceIcu/include/LegacyExports.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <stdexcept>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU array comparators: %s\n", message);
    std::abort();
}

std::int32_t CompareInt32(std::int32_t left, std::int32_t right) {
    return uprv_int32Comparator_nid_postfix(nullptr, &left, &right);
}

std::int32_t CompareUint32(std::uint32_t left, std::uint32_t right) {
    return uprv_uint32Comparator_nid_postfix(nullptr, &left, &right);
}

std::int32_t CompareUint16(std::uint16_t left, std::uint16_t right) {
    return uprv_uint16Comparator_nid_postfix(nullptr, &left, &right);
}

void TestUint32() {
    Require(CompareUint32(1, 2) == -1, "uint32: smaller value sorts first");
    Require(CompareUint32(2, 1) == 1, "uint32: larger value sorts last");
    Require(CompareUint32(7, 7) == 0, "uint32: equal values compare equal");
    Require(CompareUint32(0xFFFFFFFFu, 0) == 1, "uint32: the largest value is above zero without wrapping");
    Require(CompareUint32(0, 0xFFFFFFFFu) == -1, "uint32: zero is below the largest value without wrapping");
}

void TestUint16() {
    Require(CompareUint16(0xFFFF, 0) == 65535, "uint16: the difference uses the full 16-bit range");
    Require(CompareUint16(0, 0xFFFF) == -65535, "uint16: the reverse difference is negative");
    Require(CompareUint16(3, 3) == 0, "uint16: equal values compare equal");
    Require(CompareUint16(2, 9) == -7, "uint16: small values subtract exactly");
}

void TestInt32() {
    Require(CompareInt32(1, 2) == -1, "int32: smaller value sorts first");
    Require(CompareInt32(2, 1) == 1, "int32: larger value sorts last");
    Require(CompareInt32(5, 5) == 0, "int32: equal values compare equal");
    Require(CompareInt32(-1, 1) == -2, "int32: negative values subtract exactly");
    Require(CompareInt32(-5, -3) == -2, "int32: two negative values subtract exactly");
    Require(CompareInt32(0, -7) == 7, "int32: zero against a negative value");
}

template<typename TCall>
bool ThrowsKeepingErrno(TCall call) {
    errno = 71;
    try {
        call();
    } catch (const std::invalid_argument&) {
        return errno == 71;
    }
    return false;
}

void TestUnreadable() {
    const auto* unmapped = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    const std::uint32_t value = 1;
    for (const void* bad : {unmapped, static_cast<const void*>(nullptr)}) {
        Require(ThrowsKeepingErrno([&] { uprv_int32Comparator_nid_postfix(nullptr, bad, &value); }), "int32: unreadable left value throws");
        Require(ThrowsKeepingErrno([&] { uprv_int32Comparator_nid_postfix(nullptr, &value, bad); }), "int32: unreadable right value throws");
        Require(ThrowsKeepingErrno([&] { uprv_uint32Comparator_nid_postfix(nullptr, bad, &value); }), "uint32: unreadable left value throws");
        Require(ThrowsKeepingErrno([&] { uprv_uint32Comparator_nid_postfix(nullptr, &value, bad); }), "uint32: unreadable right value throws");
        Require(ThrowsKeepingErrno([&] { uprv_uint16Comparator_nid_postfix(nullptr, bad, &value); }), "uint16: unreadable left value throws");
        Require(ThrowsKeepingErrno([&] { uprv_uint16Comparator_nid_postfix(nullptr, &value, bad); }), "uint16: unreadable right value throws");
    }
}

}

int main() {
    TestInt32();
    TestUint32();
    TestUint16();
    TestUnreadable();
    return 0;
}
