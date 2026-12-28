#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/LibcxxStreambufTransfer.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <vector>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TAction>
void RequireInvalid(TAction&& action, std::source_location location = std::source_location::current()) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, location);
}

struct Fixture {
    LibcxxWideStreambuf stream{};
    std::array<char16_t, 3> refillInput{0xffff, 0x8000, u'r'};
    std::array<char16_t, 2> refillOutput{};
    std::vector<int> overflowValues;
    int refills = 0;
};

int APS5_VABI Underflow(void* self) {
    auto& fixture = *static_cast<Fixture*>(self);
    if (++fixture.refills != 1) return -1;
    fixture.stream.getStart = fixture.stream.getCurrent = fixture.refillInput.data();
    fixture.stream.getEnd = fixture.refillInput.data() + fixture.refillInput.size();
    return 0xffff;
}

int APS5_VABI Overflow(void* self, int value) {
    auto& fixture = *static_cast<Fixture*>(self);
    fixture.overflowValues.push_back(value);
    if (fixture.overflowValues.size() != 1) return -1;
    fixture.stream.putStart = fixture.stream.putCurrent = fixture.refillOutput.data();
    fixture.stream.putEnd = fixture.refillOutput.data() + fixture.refillOutput.size();
    return value;
}

const LibcxxWideStreambufVtable Methods = [] {
    LibcxxWideStreambufVtable methods{};
    methods.underflow = Underflow;
    methods.uflow = _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5uflowEv_nid_postfix;
    methods.overflow = Overflow;
    return methods;
}();

std::int64_t Get(LibcxxWideStreambuf* stream, char16_t* destination, std::int64_t count) {
    return _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsgetnEPwl_nid_postfix(stream, destination, count);
}

std::int64_t Put(LibcxxWideStreambuf* stream, const char16_t* source, std::int64_t count) {
    return _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE6xsputnEPKwl_nid_postfix(stream, source, count);
}

void TestLifecycle() {
    alignas(LibcxxWideStreambuf) std::array<unsigned char, sizeof(LibcxxWideStreambuf) + 8> storage;
    storage.fill(0xcc);
    auto& stream = *reinterpret_cast<LibcxxWideStreambuf*>(storage.data());
    _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEEC2Ev_nid_postfix(&stream);
    Require(!stream.getStart && !stream.getCurrent && !stream.getEnd && !stream.putStart && !stream.putCurrent && !stream.putEnd);
    Require(stream.locale.imp == _ZNSt3__16locale7classicEv_nid_postfix()->imp);

    const auto* const methods = stream.vtable;
    const auto* const header = reinterpret_cast<const void* const*>(methods);
    Require(header[-2] == nullptr && header[-1] == &_ZTINSt3__115basic_streambufIwNS_11char_traitsIwEEEE_nid_postfix);
    Require(std::strcmp(_ZTINSt3__115basic_streambufIwNS_11char_traitsIwEEEE_nid_postfix.name, "NSt3__115basic_streambufIwNS_11char_traitsIwEEEE") == 0);
    Require(_ZTINSt3__115basic_streambufIwNS_11char_traitsIwEEEE_nid_postfix.vtable == _ZTINSt3__115basic_streambufIcNS_11char_traitsIcEEEE_nid_postfix.vtable);

    char16_t character = u'x';
    methods->imbue(&stream, _ZNSt3__16locale7classicEv_nid_postfix());
    Require(methods->setbuf(&stream, &character, 1) == &stream && stream.getStart == nullptr && stream.putStart == nullptr);
    Require(methods->sync(&stream) == 0 && methods->showmanyc(&stream) == 0);
    Require(methods->underflow(&stream) == -1 && methods->uflow(&stream) == -1);
    Require(methods->pbackfail(&stream, u'a') == -1 && methods->overflow(&stream, u'a') == -1);
    Require(methods->xsgetn(&stream, &character, 1) == 0 && methods->xsputn(&stream, &character, 1) == 0 && character == u'x');
    Require(methods->seekoff(&stream, 0, 0, 8).offset == -1 && methods->seekpos(&stream, {}, 8).offset == -1);

    const LibcxxWideStreambufVtable derived{};
    stream.vtable = &derived;
    methods->destroy(&stream);
    Require(stream.vtable == methods);
    for (std::size_t i = sizeof(LibcxxWideStreambuf); i < storage.size(); ++i) Require(storage[i] == 0xcc);

    auto* const allocated = static_cast<LibcxxWideStreambuf*>(_Znwm_nid_postfix(sizeof(LibcxxWideStreambuf)));
    _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEEC2Ev_nid_postfix(allocated);
    methods->deleteObject(allocated);
}

void TestRead() {
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    std::array<char16_t, 2> initial{u'q', 0x1234};
    fixture.stream.getStart = fixture.stream.getCurrent = initial.data();
    fixture.stream.getEnd = initial.data() + initial.size();
    std::array<char16_t, 7> out;
    out.fill(u'.');
    Require(Get(&fixture.stream, out.data(), 1) == 1 && out[0] == u'q' && out[1] == u'.');
    Require(fixture.stream.getCurrent == initial.data() + 1);
    Require(Get(&fixture.stream, out.data() + 1, 6) == 4);
    Require(out == std::array<char16_t, 7>{u'q', 0x1234, 0xffff, 0x8000, u'r', u'.', u'.'});
    Require(fixture.stream.getCurrent == fixture.refillInput.data() + 3 && fixture.refills == 2);
}

void TestUflow() {
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    Require(_ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5uflowEv_nid_postfix(&fixture.stream) == 0xffff);
    Require(fixture.stream.getCurrent == fixture.refillInput.data() + 1);
    Require(_ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE5uflowEv_nid_postfix(&fixture.stream) == -1);
    Require(fixture.stream.getCurrent == fixture.refillInput.data() + 1);
}

void TestWrite() {
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    char16_t initial = 0;
    fixture.stream.putStart = fixture.stream.putCurrent = &initial;
    fixture.stream.putEnd = &initial + 1;
    const std::array<char16_t, 6> input{u'w', 0xffff, 0x1234, u'b', 0xfffe, u'z'};
    Require(Put(&fixture.stream, input.data(), input.size()) == 4);
    Require(initial == u'w' && fixture.refillOutput == std::array<char16_t, 2>{0x1234, u'b'});
    Require(fixture.overflowValues == std::vector<int>{0xffff, 0xfffe});
    Require(fixture.stream.putCurrent == fixture.refillOutput.data() + 2);
}

void TestGuardPage() {
    GuardedBuffer buffer;
    auto* const character = buffer.At<char16_t>(1);
    Fixture fixture{};
    fixture.stream.vtable = &Methods;
    std::array<char16_t, 2> bytes{u'r', u's'};
    fixture.stream.getStart = fixture.stream.getCurrent = bytes.data();
    fixture.stream.getEnd = bytes.data() + 1;
    Require(Get(&fixture.stream, character, 2) == 1 && *character == u'r' && fixture.refills == 0);
    fixture.stream.putStart = fixture.stream.putCurrent = bytes.data() + 1;
    fixture.stream.putEnd = bytes.data() + 2;
    Require(Put(&fixture.stream, character, 2) == 1 && bytes[1] == u'r' && fixture.overflowValues.empty());
    for (const std::int64_t count : {0, -1}) Require(Get(nullptr, nullptr, count) == 0 && Put(nullptr, nullptr, count) == 0);

    auto* const outside = reinterpret_cast<LibcxxWideStreambuf*>(buffer.At<void*>(1));
    RequireInvalid([&] { _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEEC2Ev_nid_postfix(outside); });
    RequireInvalid([&] { _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEED2Ev_nid_postfix(outside); });
    RequireInvalid([] { _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEEC2Ev_nid_postfix(nullptr); });
    RequireInvalid([] { _ZNSt3__115basic_streambufIwNS_11char_traitsIwEEED2Ev_nid_postfix(nullptr); });
}

template <typename TChar>
void TestSwap(void (APS5_VABI* swap)(LibcxxBasicStreambuf<TChar>*, LibcxxBasicStreambuf<TChar>*)) {
    const LibcxxBasicStreambufVtable<TChar> firstMethods{};
    const LibcxxBasicStreambufVtable<TChar> secondMethods{};
    std::array<TChar, 12> data{};
    int firstLocale = 0;
    int secondLocale = 0;
    const auto make = [&](const LibcxxBasicStreambufVtable<TChar>* methods, int* locale, TChar* start) {
        LibcxxBasicStreambuf<TChar> stream{methods, {}, start, start + 1, start + 2, start + 3, start + 4, start + 5};
        stream.locale.imp = reinterpret_cast<decltype(stream.locale.imp)>(locale);
        return stream;
    };
    auto first = make(&firstMethods, &firstLocale, data.data());
    auto second = make(&secondMethods, &secondLocale, data.data() + 6);
    const auto expectedFirst = make(&firstMethods, &secondLocale, data.data() + 6);
    const auto expectedSecond = make(&secondMethods, &firstLocale, data.data());
    const auto same = [](const auto& left, const auto& right) { return std::memcmp(&left, &right, sizeof(left)) == 0; };
    swap(&first, &second);
    Require(same(first, expectedFirst) && same(second, expectedSecond));
    swap(&first, &first);
    Require(same(first, expectedFirst));

    GuardedBuffer buffer;
    auto* const guarded = buffer.At<LibcxxBasicStreambuf<TChar>>(1);
    *guarded = second;
    buffer.ReadOnly();
    RequireInvalid([&] { swap(&first, guarded); });
    RequireInvalid([&] { swap(guarded, &first); });
    RequireInvalid([&] { swap(&first, nullptr); });
    Require(same(first, expectedFirst) && same(*guarded, expectedSecond));

    GuardedBuffer edge;
    edge.ReadableAfter();
    auto* const start = edge.At<void*>(4);
    std::memset(start, 0, 4 * sizeof(void*));
    auto* const partial = reinterpret_cast<LibcxxBasicStreambuf<TChar>*>(start);
    RequireInvalid([&] { swap(&first, partial); });
    RequireInvalid([&] { swap(partial, &first); });
    const LibcxxBasicStreambuf<TChar> empty{};
    Require(same(first, expectedFirst) && same(*partial, empty));
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestLifecycle();
    TestRead();
    TestUflow();
    TestWrite();
    TestGuardPage();
    TestSwap<char>(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE4swapERS3__nid_postfix);
    TestSwap<char16_t>(_ZNSt3__115basic_streambufIwNS_11char_traitsIwEEE4swapERS3__nid_postfix);
    std::puts("libc++ wide stream buffer tests passed");
    return 0;
}
