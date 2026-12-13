#include "prx/libSceIcu/Normalizer2Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalization.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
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
    std::fprintf(stderr, "Normalizer2Object test failed: %s\n", what);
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
    Expect(nfc != nullptr && status == Success, "get NFC instance");

    unsigned char dummyStr[64]{};
    Expect(_ZNK6icu_6811Normalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(nfc, U'\u00E9', dummyStr) == 0,
           "base getRawDecomposition returns false");

    TestSink sink;
    const std::string utf8Input = "e\xCC\x81 a\xCC\x8A";
    _ZNK6icu_6811Normalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
        nfc, 0, utf8Input.data(), static_cast<std::int32_t>(utf8Input.size()), sink.Guest(), nullptr, &status);
    Expect(status == Success && sink.bytes == "\xC3\xA9 \xC3\xA5", "base normalizeUTF8 composes UTF-8 input into sink");

    TestSink emptySink;
    _ZNK6icu_6811Normalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
        nfc, 0, nullptr, 0, emptySink.Guest(), nullptr, &status);
    Expect(status == Success && emptySink.bytes.empty(), "base normalizeUTF8 handles empty input");

    int dummyEdits = 0;
    std::int32_t unsupportedStatus = Success;
    _ZNK6icu_6811Normalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
        nfc, 0, utf8Input.data(), static_cast<std::int32_t>(utf8Input.size()), sink.Guest(), &dummyEdits, &unsupportedStatus);
    Expect(unsupportedStatus == UnsupportedError, "base normalizeUTF8 rejects non-null Edits with U_UNSUPPORTED_ERROR");

    std::int32_t preExistingFail = IllegalArgument;
    _ZNK6icu_6811Normalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
        nfc, 0, nullptr, 0, nullptr, nullptr, &preExistingFail);
    Expect(preExistingFail == IllegalArgument, "base normalizeUTF8 returns early on failing status");

    void* heapObj = uprv_malloc_nid_postfix(16);
    Expect(heapObj != nullptr, "allocate dummy Normalizer2");
    _ZN6icu_6811Normalizer2D0Ev_nid_postfix(heapObj);
    _ZN6icu_6811Normalizer2D0Ev_nid_postfix(nullptr);
    unsigned char stackObj[16]{};
    _ZN6icu_6811Normalizer2D1Ev_nid_postfix(stackObj);
    _ZN6icu_6811Normalizer2D2Ev_nid_postfix(stackObj);

    ExpectThrow([&] {
        _ZNK6icu_6811Normalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(nullptr, U'a', dummyStr);
    }, "warm up");
    errno = ERANGE;
    ExpectThrow([&] {
        _ZNK6icu_6811Normalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(nfc, U'a', nullptr);
    }, "null decomposition");
    ExpectThrow([&] {
        _ZNK6icu_6811Normalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
            nfc, 0, nullptr, 0, nullptr, nullptr, &status);
    }, "null ByteSink");
    Expect(errno == ERANGE, "errno preserved on invalid arguments");

    std::puts("normalizer2 object tests passed");
    return 0;
}
