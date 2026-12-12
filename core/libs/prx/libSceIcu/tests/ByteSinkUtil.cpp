#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/stringoptions.h"
#include "unicode/utypes.h"
#include <cstdint>
#include <string>
#include <vector>

namespace {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;
using Icu::LocaleByteSink;

constexpr auto AppendTwoBytes = &_ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix;
constexpr auto AppendCodePoint = &_ZN6icu_6812ByteSinkUtil15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE_nid_postfix;
constexpr auto AppendNonEmptyUnchanged =
    &_ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix;
constexpr auto AppendUnchanged =
    &_ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix;
constexpr auto AppendChange =
    &_ZN6icu_6812ByteSinkUtil12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix;
constexpr auto AppendRangeChange =
    &_ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix;

void APS5_VABI Append(LocaleByteSink* sink, const char* data, std::int32_t size);
char* APS5_VABI GetAppendBuffer(LocaleByteSink* sink, std::int32_t minimum, std::int32_t desired,
                                char* scratch, std::int32_t scratchCapacity, std::int32_t* capacity);

struct GuestVtable {
    void (APS5_VABI* destructors[2])(LocaleByteSink*);
    decltype(&Append) append;
    decltype(&GetAppendBuffer) getAppendBuffer;
};

constexpr GuestVtable Vtable{{}, Append, GetAppendBuffer};

struct Sink {
    const GuestVtable* vtable = &Vtable;
    std::vector<std::string> chunks;
    std::vector<std::int32_t> hints;
    const char* unchanged = nullptr;
    char buffer[512]{};
    std::int32_t capacity = 4;
    bool useScratch = false;
    char* pending = nullptr;
    std::int32_t pendingCapacity = 0;

    LocaleByteSink* Guest() { return reinterpret_cast<LocaleByteSink*>(this); }
};

void APS5_VABI Append(LocaleByteSink* sink, const char* data, std::int32_t size) {
    auto& output = *reinterpret_cast<Sink*>(sink);
    Require(data && size > 0);
    if (output.unchanged) Require(data == output.unchanged);
    if (output.pending) {
        Require(data == output.pending && size <= output.pendingCapacity);
        output.pending = nullptr;
    }
    output.chunks.emplace_back(data, static_cast<std::size_t>(size));
}

char* APS5_VABI GetAppendBuffer(LocaleByteSink* sink, std::int32_t minimum, std::int32_t desired,
                                char* scratch, std::int32_t scratchCapacity, std::int32_t* capacity) {
    auto& output = *reinterpret_cast<Sink*>(sink);
    Require(!output.pending && minimum == 4 && scratch && scratchCapacity == 200 && capacity);
    output.hints.push_back(desired);
    output.pendingCapacity = output.useScratch ? scratchCapacity : output.capacity;
    *capacity = output.pendingCapacity;
    output.pending = output.useScratch ? scratch : output.buffer;
    return output.pending;
}

constexpr std::uint8_t Source[] = {'!', 'a', 0, 0xc3, 0xa9, '?'};

void CheckCodePoints() {
    Sink sink;
    AppendTwoBytes(0x80, sink.Guest());
    AppendTwoBytes(0x7ff, sink.Guest());
    for (const auto c : {0, 0x7f, 0xe9, 0x20ac, 0x10ffff}) {
        AppendCodePoint(2, c, sink.Guest(), nullptr);
    }
    Require(sink.hints.empty());
    Require(sink.chunks == std::vector<std::string>{
        "\xc2\x80", "\xdf\xbf", std::string(1, '\0'), "\x7f", "\xc3\xa9", "\xe2\x82\xac", "\xf4\x8f\xbf\xbf"});
}

void CheckChanges() {
    constexpr char16_t replacement[] = u"A\u00e9\u20ac\U0001f600\0Z!";
    Sink small;
    std::int32_t error = U_USING_FALLBACK_WARNING;
    Require(AppendChange(2, replacement, 7, small.Guest(), nullptr, &error) == 1);
    Require(error == U_USING_FALLBACK_WARNING && !small.pending);
    Require(small.hints == std::vector<std::int32_t>{21, 18, 15, 12, 6, 3});
    Require(small.chunks == std::vector<std::string>{
        "A", "\xc3\xa9", "\xe2\x82\xac", "\xf0\x9f\x98\x80", std::string(1, '\0'), "Z"});

    Sink scratch;
    scratch.useScratch = true;
    error = U_ZERO_ERROR;
    Require(AppendRangeChange(Source + 1, Source + 5, replacement, 7, scratch.Guest(), nullptr, &error) == 1);
    Require(error == U_ZERO_ERROR && !scratch.pending);
    Require(scratch.hints == std::vector<std::int32_t>{21});
    Require(scratch.chunks == std::vector<std::string>{std::string("A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\0Z", 12)});

    Sink large;
    large.capacity = sizeof(large.buffer);
    const std::u16string wide(128, u'\u3042');
    Require(AppendChange(2, wide.data(), 128, large.Guest(), nullptr, &error) == 1);
    std::string expected;
    for (int i = 0; i < 128; ++i) expected += "\xe3\x81\x82";
    Require(large.hints == std::vector<std::int32_t>{384});
    Require(!large.pending && large.chunks == std::vector<std::string>{expected});
}

void CheckUnchanged() {
    Sink sink;
    std::int32_t error = U_USING_DEFAULT_WARNING;
    sink.unchanged = reinterpret_cast<const char*>(Source + 1);
    AppendNonEmptyUnchanged(Source + 1, 2, sink.Guest(), U_EDITS_NO_RESET, nullptr);
    Require(AppendUnchanged(Source + 1, Source + 5, sink.Guest(), 0, nullptr, &error) == 1);
    AppendNonEmptyUnchanged(Source, 1, sink.Guest(), U_OMIT_UNCHANGED_TEXT, nullptr);
    Require(AppendUnchanged(Source, Source + 1, sink.Guest(), U_OMIT_UNCHANGED_TEXT | U_EDITS_NO_RESET,
                            nullptr, &error) == 1);
    Require(error == U_USING_DEFAULT_WARNING && sink.hints.empty());
    Require(sink.chunks == std::vector<std::string>{std::string("a\0", 2), std::string("a\0\xc3\xa9", 4)});
}

void CheckEarlyReturns() {
    Sink sink;
    alignas(8) std::uint8_t edits[128]{};
    std::int32_t error = U_ZERO_ERROR;
    Require(AppendChange(1, u"", 0, sink.Guest(), nullptr, &error) == 1);
    Require(AppendRangeChange(Source, Source + 1, u"", 0, sink.Guest(), nullptr, &error) == 1);
    Require(AppendUnchanged(Source, Source, sink.Guest(), 0, edits, &error) == 1);
    Require(error == U_ZERO_ERROR);

    const auto* start = reinterpret_cast<const std::uint8_t*>(std::uintptr_t{1});
    const auto* limit = reinterpret_cast<const std::uint8_t*>(std::uintptr_t{INT32_MAX} + 2);
    error = U_ILLEGAL_ARGUMENT_ERROR;
    Require(AppendChange(1, u"x", 1, sink.Guest(), edits, &error) == 0);
    Require(AppendRangeChange(start, limit, u"x", 1, sink.Guest(), edits, &error) == 0);
    Require(AppendUnchanged(start, limit, sink.Guest(), 0, edits, &error) == 0);
    Require(error == U_ILLEGAL_ARGUMENT_ERROR);

    error = U_ZERO_ERROR;
    Require(AppendRangeChange(start, limit, u"x", 1, sink.Guest(), edits, &error) == 0);
    Require(error == U_INDEX_OUTOFBOUNDS_ERROR);
    error = U_USING_DEFAULT_WARNING;
    Require(AppendUnchanged(start, limit, sink.Guest(), 0, edits, &error) == 0);
    Require(error == U_INDEX_OUTOFBOUNDS_ERROR);
    Require(sink.hints.empty() && sink.chunks.empty());
}

void CheckUnsupportedEdits() {
    Sink sink;
    alignas(8) std::uint8_t edits[128]{};
    std::int32_t error = U_ZERO_ERROR;
    const auto before = NotImplementedCalls_nid_no_patch();
    RequireThrows([&] { AppendCodePoint(1, 'A', sink.Guest(), edits); });
    RequireThrows([&] { AppendChange(1, u"x", 1, sink.Guest(), edits, &error); });
    RequireThrows([&] { AppendRangeChange(Source, Source + 1, u"x", 1, sink.Guest(), edits, &error); });
    RequireThrows([&] { AppendChange(1, u"", 0, sink.Guest(), edits, &error); });
    RequireThrows([&] { AppendNonEmptyUnchanged(Source, 1, sink.Guest(), 0, edits); });
    RequireThrows([&] { AppendUnchanged(Source, Source + 1, sink.Guest(), U_OMIT_UNCHANGED_TEXT, edits, &error); });
    Require(NotImplementedCalls_nid_no_patch() - before == 6);
    Require(error == U_ZERO_ERROR && sink.hints.empty() && sink.chunks.empty());
}

void CheckInvalidInput() {
    Sink sink;
    std::int32_t error = U_ZERO_ERROR;
    const char16_t truncated[] = {u'A', 0xd800};
    const auto before = NotImplementedCalls_nid_no_patch();
    RequireThrows([&] { AppendChange(1, truncated, 2, sink.Guest(), nullptr, &error); });
    RequireThrows([&] { AppendCodePoint(1, 0x110000, sink.Guest(), nullptr); });
    Require(sink.hints.empty() && sink.chunks.empty());

    sink.capacity = 3;
    RequireThrows([&] { AppendChange(1, u"x", 1, sink.Guest(), nullptr, &error); });
    Require(NotImplementedCalls_nid_no_patch() - before == 3);
    Require(sink.hints == std::vector<std::int32_t>{3} && sink.chunks.empty());
}

}

int main() {
    CheckCodePoints();
    CheckChanges();
    CheckUnchanged();
    CheckEarlyReturns();
    CheckUnsupportedEdits();
    CheckInvalidInput();
}
