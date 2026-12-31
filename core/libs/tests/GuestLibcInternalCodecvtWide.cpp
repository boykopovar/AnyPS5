#include "GuardedBuffer.hpp"
#include "prx/libSceLibcInternal/include/CodecvtWide.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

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

template <typename TAction>
bool Faults(TAction action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void CheckLongRanges() {
    std::string bytes(4093, 'x');
    for (int index = 0; index < 700; ++index) bytes += "\xe2\x82\xac";
    const std::u16string text = std::u16string(4093, u'x') + std::u16string(700, u'\u20ac');
    for (std::size_t offset = 0; offset < 3; ++offset) {
        std::vector<char> source(offset + bytes.size());
        std::memcpy(source.data() + offset, bytes.data(), bytes.size());
        const char* const first = source.data() + offset;
        const char* const last = first + bytes.size();
        std::vector<char16_t> wide(text.size());
        const char* next1 = nullptr;
        char16_t* next2 = nullptr;
        REQUIRE(In(nullptr, nullptr, first, last, &next1, wide.data(), wide.data() + wide.size(), &next2) == Ok);
        REQUIRE(next1 == last && next2 == wide.data() + wide.size() && std::equal(wide.begin(), wide.end(), text.begin()));
        std::uint64_t state[2]{};
        REQUIRE(Length(nullptr, state, first, last, 4094) == 4096);
        std::vector<char> narrow(bytes.size());
        const char16_t* nextWide = nullptr;
        char* nextNarrow = nullptr;
        REQUIRE(Out(nullptr, state, wide.data(), wide.data() + wide.size(), &nextWide, narrow.data(), narrow.data() + narrow.size(), &nextNarrow) == Ok);
        REQUIRE(nextNarrow == narrow.data() + narrow.size() && std::equal(narrow.begin(), narrow.end(), bytes.begin()));
    }
}

void CheckInaccessible() {
    char* const bad = reinterpret_cast<char*>(std::uintptr_t{0x10});
    char source[] = "ab";
    char16_t wide[4]{};
    const char16_t* wideNext = nullptr;
    const char* next1 = nullptr;
    char16_t* next2 = nullptr;
    char* narrowNext = nullptr;
    std::uint64_t state[2]{};
    REQUIRE(Faults([&] { In(nullptr, state, bad, bad + 2, &next1, wide, wide + 4, &next2); }));
    REQUIRE(Faults([&] { In(nullptr, state, source, source + 2, nullptr, wide, wide + 4, &next2); }));
    REQUIRE(Faults([&] { In(nullptr, state, source, source + 2, &next1, wide, wide + 4, nullptr); }));
    auto* const badWide = reinterpret_cast<char16_t*>(bad);
    REQUIRE(Faults([&] { In(nullptr, state, source, source + 2, &next1, badWide, badWide + 4, &next2); }));
    REQUIRE(Faults([&] { Out(nullptr, state, badWide, badWide + 1, &wideNext, source, source + 2, &narrowNext); }));
    REQUIRE(Faults([&] { Out(nullptr, state, wide, wide + 1, &wideNext, bad, bad + 2, &narrowNext); }));
    REQUIRE(Faults([&] { Unshift(nullptr, state, source, source + 2, nullptr); }));
    REQUIRE(Faults([&] { Length(nullptr, state, bad, bad + 2, 1); }));
    REQUIRE(Faults([&] { Length(nullptr, nullptr, source, source + 2, 1); }));
    REQUIRE(Length(nullptr, nullptr, source, source + 2, 0) == 0);

    GuardedBuffer guarded;
    auto* const tail = guarded.At<char>(2);
    std::memcpy(tail, "z\xc3", 2);
    REQUIRE(In(nullptr, state, tail, tail + 2, &next1, wide, wide + 4, &next2) == Partial && next1 == tail + 1);
    REQUIRE(In(nullptr, state, tail, tail + 9, &next1, wide, wide + 1, &next2) == Partial && next1 == tail + 1);
}

}

int main() {
    CheckLongRanges();
    CheckInaccessible();
    CheckIn();
    CheckOut();
    CheckUnshiftAndLength();
    std::puts("libc internal codecvt wide checks passed");
    return 0;
}
