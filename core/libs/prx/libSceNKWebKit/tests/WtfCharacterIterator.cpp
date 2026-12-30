#include "prx/libSceIcu/Iterator.hpp"
#include "prx/libSceNKWebKit/include/WtfCharacterIteratorExports.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <source_location>
#include <stdexcept>

namespace {

constexpr auto Create = _ZN3WTF14createIteratorENS_10StringViewE;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "WTF character iterator check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

void CheckStart(UCharIterator& it, const void* data, std::int32_t length) {
    Require(it.context == data && it.length == length && it.limit == length);
    Require(it.start == 0 && it.index == 0 && it.reservedField == 0 && !it.reservedFn);
    Require(it.getIndex && it.move && it.hasNext && it.hasPrevious && it.current && it.next && it.previous && it.getState && it.setState);
    Require(!it.hasPrevious(&it) && it.previous(&it) == -1 && it.index == 0);
}

void CheckEnd(UCharIterator& it) {
    Require(!it.hasNext(&it) && it.current(&it) == -1);
    Require(it.next(&it) == -1 && it.index == it.limit);
}

void TestLatin1() {
    unsigned char text[] = {'a', 0xe9, 0, 0xff};
    auto it = Create({text, 4, true});
    CheckStart(it, text, 4);
    Require(it.hasNext(&it) && it.current(&it) == 'a' && it.index == 0);
    Require(it.next(&it) == 'a' && it.hasPrevious(&it));
    const auto saved = it.getState(&it);
    Require(saved == 1 && it.next(&it) == 0xe9 && it.next(&it) == 0 && it.next(&it) == 0xff);
    CheckEnd(it);
    Require(it.previous(&it) == 0xff && it.index == 3);
    std::int32_t status = 8;
    it.setState(&it, saved, &status);
    Require(status == 8 && it.current(&it) == 0xe9);
    text[1] = 'b';
    Require(it.current(&it) == 'b');
    it.start = 1;
    it.limit = 3;
    Require(it.getIndex(&it, UITER_ZERO) == 0 && it.getIndex(&it, UITER_LENGTH) == 4);
    Require(it.getIndex(&it, UITER_START) == 1 && it.getIndex(&it, UITER_LIMIT) == 3);
    Require(!it.hasPrevious(&it) && it.previous(&it) == -1 && it.index == 1);
    Require(it.move(&it, 1, UITER_START) == 2 && it.getIndex(&it, UITER_CURRENT) == 2);
    Require(it.move(&it, 1, UITER_CURRENT) == 3);
    CheckEnd(it);
    Require(it.move(&it, 2, UITER_LIMIT) == 5 && it.index == 5);
    Require(it.current(&it) == -1 && it.next(&it) == -1 && it.index == 5);
    it.setState(&it, 4, nullptr);
    Require(it.getState(&it) == 4);
}

void TestUtf16() {
    const char16_t text[] = {0x4e2d, 0xd83d, 0xde00, 0};
    auto it = Create({text, 4, false});
    CheckStart(it, text, 4);
    Require(it.next(&it) == 0x4e2d && it.next(&it) == 0xd83d);
    const auto saved = it.getState(&it);
    Require(saved == 2 && it.current(&it) == 0xde00 && it.index == 2);
    Require(it.next(&it) == 0xde00 && it.next(&it) == 0);
    CheckEnd(it);
    Require(it.move(&it, -9, UITER_CURRENT) == 0 && it.move(&it, 9, UITER_START) == 4);
    std::int32_t status = 0;
    it.setState(&it, saved, &status);
    Require(status == 0 && it.index == 2 && it.previous(&it) == 0xd83d);
    it.setState(&it, 5, &status);
    Require(status == 8 && it.index == 1);
}

void TestOversizedView() {
    const char16_t text[] = u"a";
    for (bool narrow : {false, true}) {
        bool rejected = false;
        try {
            static_cast<void>(Create({text, UINT32_MAX, narrow}));
        } catch (const std::length_error&) {
            rejected = true;
        }
        Require(rejected);
    }
}

void TestMixedWidths() {
    const unsigned char narrow[] = {0xe9, 0, 0xff};
    const char16_t wide[] = {0xe9, 0, 0xff};
    auto a = Create({narrow, 3, true});
    auto b = Create({wide, 3, false});
    Require(u_strCompareIter_nid_postfix(&a, &b, 0) == 0 && a.index == 3 && b.index == 3);
    auto empty = Create({nullptr, 0, true});
    CheckStart(empty, nullptr, 0);
    CheckEnd(empty);
    auto nullView = Create({nullptr, 0, false});
    CheckStart(nullView, nullptr, 0);
    CheckEnd(nullView);
}

}

int main() {
    TestLatin1();
    TestUtf16();
    TestOversizedView();
    TestMixedWidths();
    return 0;
}
