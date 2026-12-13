#include "prx/libSceIcu/FilteredNormalizer2Object.hpp"
#include "prx/libSceIcu/Normalization.hpp"
#include "prx/libSceIcu/Set.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "unicode/uniset.h"
#include "unicode/unistr.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t UnsupportedError = 16;

using Append = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size);

constexpr std::array<Append, 3> SinkVtable = {nullptr, nullptr, AppendBytes};

struct TestSink {
    const Append* vtable = SinkVtable.data();
    std::string bytes;

    Icu::LocaleByteSink* Guest() {
        return reinterpret_cast<Icu::LocaleByteSink*>(this);
    }
};

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size) {
    auto* output = reinterpret_cast<TestSink*>(sink);
    if (size < 0) std::abort();
    output->bytes.append(data, static_cast<std::size_t>(size));
}

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FilteredNormalizer2Object test failed: %s\n", what);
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

    std::int32_t status = Success;
    const Icu::Normalizer2* nfc = unorm2_getNFCInstance_nid_postfix(&status);
    const Icu::Normalizer2* nfd = unorm2_getNFDInstance_nid_postfix(&status);
    Expect(nfc != nullptr && nfd != nullptr && status == Success, "get NFC/NFD instances");

    USet* filter = uset_openEmpty_nid_postfix();
    uset_add_nid_postfix(filter, U'e');
    uset_add_nid_postfix(filter, 0x0301);
    uset_add_nid_postfix(filter, U'\u00E9');

    Icu::Normalizer2* filteredNfc = unorm2_openFiltered_nid_postfix(nfc, filter, &status);
    Icu::Normalizer2* filteredNfd = unorm2_openFiltered_nid_postfix(nfd, filter, &status);
    Expect(filteredNfc != nullptr && filteredNfd != nullptr && status == Success, "open filtered normalizers");

    icu::UnicodeString decomp;
    Expect(_ZNK6icu_6819FilteredNormalizer216getDecompositionEiRNS_13UnicodeStringE_nid_postfix(filteredNfd, U'\u00E9', &decomp) == 1 &&
               decomp == icu::UnicodeString(u"e\u0301"),
           "getDecomposition returns decomposition inside filter");
    Expect(_ZNK6icu_6819FilteredNormalizer216getDecompositionEiRNS_13UnicodeStringE_nid_postfix(filteredNfd, U'\u00C5', &decomp) == 0,
           "getDecomposition returns false outside filter");

    icu::UnicodeString rawDecomp;
    Expect(_ZNK6icu_6819FilteredNormalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(filteredNfc, U'\u00E9', &rawDecomp) == 1 &&
               rawDecomp == icu::UnicodeString(u"e\u0301"),
           "getRawDecomposition returns mapping inside filter");
    Expect(_ZNK6icu_6819FilteredNormalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(filteredNfc, U'\u00C5', &rawDecomp) == 0,
           "getRawDecomposition returns false outside filter");

    const icu::UnicodeString src(u"e\u0301 a\u030A");
    icu::UnicodeString dest(u"old");
    Expect(_ZNK6icu_6819FilteredNormalizer29normalizeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
               filteredNfc, &src, &dest, &status) == &dest &&
               status == Success && dest == icu::UnicodeString(u"\u00E9 a\u030A"),
           "normalize only normalizes filtered characters");

    icu::UnicodeString prefixed(u"x");
    Expect(_ZNK6icu_6819FilteredNormalizer29normalizeERKNS_13UnicodeStringERS1_17USetSpanConditionR10UErrorCode_nid_postfix(
               filteredNfc, &src, &prefixed, 2, &status) == &prefixed &&
               status == Success && prefixed == icu::UnicodeString(u"x\u00E9 a\u030A"),
           "normalize spanCondition appends normalized span");

    icu::UnicodeString first(u"e");
    const icu::UnicodeString second(u"\u0301");
    Expect(_ZNK6icu_6819FilteredNormalizer224normalizeSecondAndAppendERNS_13UnicodeStringERKS1_R10UErrorCode_nid_postfix(
               filteredNfc, &first, &second, &status) == &first &&
               status == Success && first == icu::UnicodeString(u"\u00E9"),
           "normalizeSecondAndAppend composes across boundary");

    icu::UnicodeString firstRaw(u"e");
    Expect(_ZNK6icu_6819FilteredNormalizer26appendERNS_13UnicodeStringERKS1_R10UErrorCode_nid_postfix(
               filteredNfc, &firstRaw, &second, &status) == &firstRaw &&
               status == Success && firstRaw == icu::UnicodeString(u"\u00E9"),
           "append composes normalized suffix inside filter");

    icu::UnicodeString firstBool(u"a");
    const icu::UnicodeString secondBool(u"\u030A");
    Expect(_ZNK6icu_6819FilteredNormalizer224normalizeSecondAndAppendERNS_13UnicodeStringERKS1_aR10UErrorCode_nid_postfix(
               filteredNfc, &firstBool, &secondBool, 0, &status) == &firstBool &&
               status == Success && firstBool == icu::UnicodeString(u"a\u030A"),
           "normalizeSecondAndAppend(doNormalize=0) keeps excluded characters untouched");

    TestSink utf8Sink;
    const std::string utf8In = "e\xCC\x81 a\xCC\x8A";
    _ZNK6icu_6819FilteredNormalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
        filteredNfc, 0, utf8In.data(), static_cast<std::int32_t>(utf8In.size()), utf8Sink.Guest(), nullptr, &status);
    Expect(status == Success && utf8Sink.bytes == "\xC3\xA9 a\xCC\x8A", "normalizeUTF8 normalizes filtered UTF-8 span");

    TestSink utf8SpanSink;
    _ZNK6icu_6819FilteredNormalizer213normalizeUTF8EjPKciRNS_8ByteSinkEPNS_5EditsE17USetSpanConditionR10UErrorCode_nid_postfix(
        filteredNfc, 0, utf8In.data(), static_cast<std::int32_t>(utf8In.size()), utf8SpanSink.Guest(), nullptr, 2, &status);
    Expect(status == Success && utf8SpanSink.bytes == "\xC3\xA9 a\xCC\x8A", "7-arg normalizeUTF8 with USET_SPAN_SIMPLE works");

    std::int32_t aliasStatus = Success;
    _ZNK6icu_6819FilteredNormalizer29normalizeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
        filteredNfc, &dest, &dest, &aliasStatus);
    Expect(aliasStatus == IllegalArgument, "aliased src/dest sets U_ILLEGAL_ARGUMENT_ERROR");

    int dummyEdits = 0;
    std::int32_t editsStatus = Success;
    _ZNK6icu_6819FilteredNormalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
        filteredNfc, 0, utf8In.data(), static_cast<std::int32_t>(utf8In.size()), utf8Sink.Guest(), &dummyEdits, &editsStatus);
    Expect(editsStatus == UnsupportedError, "non-null Edits returns U_UNSUPPORTED_ERROR");

    _ZN6icu_6819FilteredNormalizer2D2Ev_nid_postfix(filteredNfd);
    _ZN6icu_6819FilteredNormalizer2D1Ev_nid_postfix(filteredNfd);
    _ZN6icu_6819FilteredNormalizer2D0Ev_nid_postfix(filteredNfd);
    _ZN6icu_6819FilteredNormalizer2D0Ev_nid_postfix(filteredNfc);
    _ZN6icu_6819FilteredNormalizer2D0Ev_nid_postfix(nullptr);
    uset_close_nid_postfix(filter);

    ExpectThrow([&] {
        _ZNK6icu_6819FilteredNormalizer216getDecompositionEiRNS_13UnicodeStringE_nid_postfix(nullptr, U'a', &decomp);
    }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] {
        _ZNK6icu_6819FilteredNormalizer216getDecompositionEiRNS_13UnicodeStringE_nid_postfix(nfc, U'a', &decomp);
    }, "rejects non-filtered Normalizer2");
    Expect(errno == ERANGE, "errno preserved on invalid normalizer throw");

    std::puts("filtered normalizer2 object tests passed");
    return 0;
}
