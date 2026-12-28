#include "prx/libSceLibcInternal/include/CodecvtWide.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int Ok = 0;
constexpr int Partial = 1;
constexpr int Error = 2;

void Require(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "libc internal codecvt wide check failed at line %d\n", line);
    std::exit(1);
}
#define REQUIRE(value) Require((value), __LINE__)

const auto In = _ZNKSt7codecvtIwc9_MbstatetE5do_inERS0_PKcS4_RS4_PwS6_RS6__nid_postfix;
const auto Out = _ZNKSt7codecvtIwc9_MbstatetE6do_outERS0_PKwS4_RS4_PcS6_RS6__nid_postfix;
const auto Unshift = _ZNKSt7codecvtIwc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix;
const auto Length = _ZNKSt7codecvtIwc9_MbstatetE9do_lengthERS0_PKcS4_m_nid_postfix;

void CheckIn() {
    const char source[] = "a\xc3\xa9\xe2\x82\xac\0z";
    const char* last = source + sizeof(source) - 1;
    std::uint64_t state[2]{};
    char16_t wide[8]{};
    const char* next1 = nullptr;
    char16_t* next2 = nullptr;
    REQUIRE(In(nullptr, state, source, last, &next1, wide, wide + 8, &next2) == Ok);
    REQUIRE(next1 == last && next2 == wide + 5);
    REQUIRE(wide[0] == u'a' && wide[1] == 0x00e9 && wide[2] == 0x20ac && wide[3] == 0 && wide[4] == u'z');
    REQUIRE(In(nullptr, state, source, last, &next1, wide, wide + 2, &next2) == Partial);
    REQUIRE(next1 == source + 3 && next2 == wide + 2);
    REQUIRE(In(nullptr, state, source, source + 2, &next1, wide, wide + 8, &next2) == Partial);
    REQUIRE(next1 == source + 1 && next2 == wide + 1);
    const char invalid[] = "b\xff";
    REQUIRE(In(nullptr, state, invalid, invalid + 2, &next1, wide, wide + 8, &next2) == Error);
    REQUIRE(next1 == invalid + 1 && next2 == wide + 1);
    REQUIRE(In(nullptr, state, source, source, &next1, wide, wide, &next2) == Ok);
}

void CheckOut() {
    const char16_t source[] = {u'a', 0x00e9, 0x20ac};
    std::uint64_t state[2]{};
    char bytes[16]{};
    const char16_t* next1 = nullptr;
    char* next2 = nullptr;
    REQUIRE(Out(nullptr, state, source, source + 3, &next1, bytes, bytes + 16, &next2) == Ok);
    REQUIRE(next1 == source + 3 && next2 == bytes + 6);
    REQUIRE(std::memcmp(bytes, "a\xc3\xa9\xe2\x82\xac", 6) == 0);
    std::memset(bytes, '#', sizeof(bytes));
    REQUIRE(Out(nullptr, state, source, source + 3, &next1, bytes, bytes + 5, &next2) == Partial);
    REQUIRE(next1 == source + 2 && next2 == bytes + 3 && bytes[3] == '#' && bytes[5] == '#');
    REQUIRE(Out(nullptr, state, source, source + 3, &next1, bytes, bytes, &next2) == Partial);
    REQUIRE(next1 == source && next2 == bytes);
}

void CheckUnshiftAndLength() {
    std::uint64_t state[2]{};
    char bytes[4] = {'#', '#', '#', '#'};
    char* next = nullptr;
    REQUIRE(Unshift(nullptr, state, bytes, bytes + 4, &next) == Ok);
    REQUIRE(next == bytes && bytes[0] == '#');
    REQUIRE(Unshift(nullptr, state, bytes, bytes, &next) == Ok && next == bytes);

    const char source[] = "a\xc3\xa9\xe2\x82\xac";
    const char* last = source + 6;
    REQUIRE(Length(nullptr, state, source, last, 0) == 0);
    REQUIRE(Length(nullptr, state, source, last, 2) == 3);
    REQUIRE(Length(nullptr, state, source, last, 9) == 6);
    std::uint64_t partial[2]{};
    REQUIRE(Length(nullptr, partial, source, source + 2, 9) == 1);
    REQUIRE(Length(nullptr, partial, source + 2, source + 3, 9) == 1);
}

}

int main() {
    CheckIn();
    CheckOut();
    CheckUnshiftAndLength();
    std::puts("libc internal codecvt wide checks passed");
    return 0;
}
