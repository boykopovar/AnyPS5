#include "prx/libSceIcu/ByteSinkUtil.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IndexOutOfBounds = 8;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::uint32_t OmitUnchangedText = 0x4000;

using Append = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size);

constexpr std::array<Append, 3> SinkVtable = {nullptr, nullptr, AppendBytes};

struct TestSink {
    const Append* vtable = SinkVtable.data();
    std::string bytes;

    Icu::LocaleByteSink* Guest() { return reinterpret_cast<Icu::LocaleByteSink*>(this); }
};

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size) {
    auto* output = reinterpret_cast<TestSink*>(sink);
    if (size < 0) std::abort();
    output->bytes.append(data, static_cast<std::size_t>(size));
}

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "ByteSinkUtil test failed: %s\n", what);
    std::abort();
}

template <typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return;
    }
    Expect(false, what);
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());

    TestSink sink;
    std::int32_t status = Success;
    const char16_t mixed[] = {u'a', u'\u00E9', 0xD83D, 0xDE00};
    Expect(_ZN6icu_6812ByteSinkUtil12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
               3, mixed, 4, sink.Guest(), nullptr, &status) == 1 &&
               status == Success && sink.bytes == "a\xC3\xA9\xF0\x9F\x98\x80",
           "appendChange converts UTF-16 BMP and supplementary characters to UTF-8");

    sink.bytes.clear();
    const std::uint8_t dummy[5]{};
    Expect(_ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
               dummy, dummy + 5, mixed, 2, sink.Guest(), nullptr, &status) == 1 &&
               status == Success && sink.bytes == "a\xC3\xA9",
           "range appendChange emits UTF-8");

    const auto* fakeBase = reinterpret_cast<const std::uint8_t*>(std::uintptr_t{0x10000});
    const auto* overflowLimit =
        reinterpret_cast<const std::uint8_t*>(std::uintptr_t{0x10000} + static_cast<std::uintptr_t>(std::numeric_limits<std::int32_t>::max()) + 2);
    std::int32_t overflowStatus = Success;
    Expect(_ZN6icu_6812ByteSinkUtil12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
               fakeBase, overflowLimit, mixed, 2, sink.Guest(), nullptr, &overflowStatus) == 0 &&
               overflowStatus == IndexOutOfBounds,
           "range appendChange rejects span > INT32_MAX");

    sink.bytes.clear();
    _ZN6icu_6812ByteSinkUtil15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE_nid_postfix(1, 0x1F600, sink.Guest(), nullptr);
    _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(0x00E9, sink.Guest());
    Expect(sink.bytes == "\xF0\x9F\x98\x80\xC3\xA9", "appendCodePoint and appendTwoBytes emit UTF-8");

    sink.bytes.clear();
    const std::uint8_t utf8Raw[] = {'h', 'i'};
    _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(
        utf8Raw, 2, sink.Guest(), 0, nullptr);
    Expect(sink.bytes == "hi", "appendNonEmptyUnchanged copies unchanged bytes");
    _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(
        utf8Raw, 2, sink.Guest(), OmitUnchangedText, nullptr);
    Expect(sink.bytes == "hi", "U_OMIT_UNCHANGED_TEXT skips sink output");

    sink.bytes.clear();
    Expect(_ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(
               utf8Raw, utf8Raw + 2, sink.Guest(), 0, nullptr, &status) == 1 &&
               status == Success && sink.bytes == "hi",
           "appendUnchanged appends span");
    Expect(_ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(
               utf8Raw, utf8Raw, sink.Guest(), 0, nullptr, &status) == 1 &&
               sink.bytes == "hi",
           "empty appendUnchanged succeeds without writing");

    std::int32_t preFailed = MemoryAllocationError;
    Expect(_ZN6icu_6812ByteSinkUtil15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode_nid_postfix(
               utf8Raw, utf8Raw + 2, sink.Guest(), 0, nullptr, &preFailed) == 0 &&
               preFailed == MemoryAllocationError,
           "pre-failed status returns early");

    ExpectThrow([&] {
        _ZN6icu_6812ByteSinkUtil14appendTwoBytesEiRNS_8ByteSinkE_nid_postfix(0x41, sink.Guest());
    }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] {
        _ZN6icu_6812ByteSinkUtil23appendNonEmptyUnchangedEPKhiRNS_8ByteSinkEjPNS_5EditsE_nid_postfix(
            utf8Raw, 0, sink.Guest(), 0, nullptr);
    }, "rejects non-positive length");
    Expect(errno == ERANGE, "errno preserved on ByteSinkUtil throw");

    std::puts("bytesink util tests passed");
    return 0;
}
