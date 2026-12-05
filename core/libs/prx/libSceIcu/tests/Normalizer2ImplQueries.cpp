#include "prx/libSceIcu/libSceIcu.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr std::int32_t Success = 0;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "%s returned %lld, expected %lld\n", what, static_cast<long long>(actual), static_cast<long long>(expected));
    std::abort();
}

void ExpectAt(bool condition, const char* what, std::int64_t value) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s at 0x%llx\n", what, static_cast<unsigned long long>(value));
    std::abort();
}

template <typename Exception, typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    Expect(false, what);
}

const Icu::Normalizer2Impl* NfcImpl() {
    std::int32_t error = Success;
    const auto* nfc = _ZN6icu_6811Normalizer214getNFCInstanceER10UErrorCode_nid_postfix(&error);
    ExpectInt(error, Success, "getNFCInstance status");
    Expect(nfc != nullptr, "getNFCInstance");
    const auto* impl = _ZN6icu_6818Normalizer2Factory7getImplEPKNS_11Normalizer2E_nid_postfix(nfc);
    Expect(impl != nullptr, "getImpl");
    return impl;
}

const Icu::Normalizer2Impl* NfkcImpl() {
    std::int32_t error = Success;
    const auto* impl = _ZN6icu_6818Normalizer2Factory11getNFKCImplER10UErrorCode_nid_postfix(&error);
    ExpectInt(error, Success, "getNFKCImpl status");
    Expect(impl != nullptr, "getNFKCImpl");
    return impl;
}

void TestHangulPredicates() {
    ExpectInt(_ZN6icu_686Hangul8isHangulEi_nid_postfix(0xabff), 0, "isHangul before the syllables");
    ExpectInt(_ZN6icu_686Hangul8isHangulEi_nid_postfix(0xac00), 1, "isHangul first syllable");
    ExpectInt(_ZN6icu_686Hangul8isHangulEi_nid_postfix(0xd7a3), 1, "isHangul last syllable");
    ExpectInt(_ZN6icu_686Hangul8isHangulEi_nid_postfix(0xd7a4), 0, "isHangul after the syllables");
    ExpectInt(_ZN6icu_686Hangul8isHangulEi_nid_postfix(-1), 0, "isHangul negative");
    ExpectInt(_ZN6icu_686Hangul10isHangulLVEi_nid_postfix(0xac00), 1, "isHangulLV first syllable");
    ExpectInt(_ZN6icu_686Hangul10isHangulLVEi_nid_postfix(0xac01), 0, "isHangulLV LVT syllable");
    ExpectInt(_ZN6icu_686Hangul10isHangulLVEi_nid_postfix(0xac1c), 1, "isHangulLV second LV syllable");
    ExpectInt(_ZN6icu_686Hangul10isHangulLVEi_nid_postfix(0xd7a4), 0, "isHangulLV after the syllables");
    ExpectInt(_ZN6icu_686Hangul10isHangulLVEi_nid_postfix(0xabe4), 0, "isHangulLV before the syllables");
    ExpectInt(_ZN6icu_686Hangul10isHangulLVEi_nid_postfix(INT32_MIN), 0, "isHangulLV minimum");
    for (std::int32_t c = 0x10f0; c < 0x11d0; ++c) {
        const bool l = c >= 0x1100 && c <= 0x1112;
        const bool v = c >= 0x1161 && c <= 0x1175;
        const bool t = c >= 0x11a8 && c <= 0x11c2;
        ExpectAt(_ZN6icu_686Hangul7isJamoLEi_nid_postfix(c) == (l ? 1 : 0), "isJamoL", c);
        ExpectAt(_ZN6icu_686Hangul7isJamoVEi_nid_postfix(c) == (v ? 1 : 0), "isJamoV", c);
        ExpectAt(_ZN6icu_686Hangul7isJamoTEi_nid_postfix(c) == (t ? 1 : 0), "isJamoT", c);
        ExpectAt(_ZN6icu_686Hangul6isJamoEi_nid_postfix(c) == (l || v || t ? 1 : 0), "isJamo", c);
    }
    ExpectInt(_ZN6icu_686Hangul7isJamoLEi_nid_postfix(INT32_MIN), 0, "isJamoL minimum");
    ExpectInt(_ZN6icu_686Hangul7isJamoTEi_nid_postfix(INT32_MAX), 0, "isJamoT maximum");
}

void TestHangulDecomposition() {
    for (std::int32_t c = 0xac00; c <= 0xd7a3; ++c) {
        const std::int32_t index = c - 0xac00;
        const std::int32_t l = index / 588;
        const std::int32_t v = index % 588 / 28;
        const std::int32_t t = index % 28;
        char16_t buffer[3] = {0xffff, 0xffff, 0xffff};
        const std::int32_t length = _ZN6icu_686Hangul9decomposeEiPDs_nid_postfix(c, buffer);
        ExpectAt(length == (t == 0 ? 2 : 3), "decompose length", c);
        ExpectAt(buffer[0] == 0x1100 + l && buffer[1] == 0x1161 + v, "decompose L and V", c);
        ExpectAt(t == 0 ? buffer[2] == 0xffff : buffer[2] == 0x11a7 + t, "decompose T", c);
        char16_t raw[2] = {};
        _ZN6icu_686Hangul19getRawDecompositionEiPDs_nid_postfix(c, raw);
        if (t == 0)
            ExpectAt(raw[0] == 0x1100 + l && raw[1] == 0x1161 + v, "getRawDecomposition LV", c);
        else
            ExpectAt(raw[0] == c - t && raw[1] == 0x11a7 + t, "getRawDecomposition LVT", c);
    }
    ExpectThrow<std::invalid_argument>([] { _ZN6icu_686Hangul9decomposeEiPDs_nid_postfix(0xac01, nullptr); }, "decompose with null buffer");
    ExpectThrow<std::invalid_argument>([] { _ZN6icu_686Hangul19getRawDecompositionEiPDs_nid_postfix(0xac01, nullptr); },
                                       "getRawDecomposition with null buffer");
}

void TestCombiningClassAndFcd(const Icu::Normalizer2Impl* impl) {
    ExpectInt(_ZNK6icu_6815Normalizer2Impl21getCCFromYesOrMaybeCPEi_nid_postfix(impl, 'A'), 0, "getCCFromYesOrMaybeCP A");
    ExpectInt(_ZNK6icu_6815Normalizer2Impl21getCCFromYesOrMaybeCPEi_nid_postfix(impl, 0x301), 230, "getCCFromYesOrMaybeCP U+0301");
    ExpectInt(_ZNK6icu_6815Normalizer2Impl21getCCFromYesOrMaybeCPEi_nid_postfix(impl, 0x316), 220, "getCCFromYesOrMaybeCP U+0316");
    ExpectInt(_ZNK6icu_6815Normalizer2Impl21getCCFromYesOrMaybeCPEi_nid_postfix(impl, 0x327), 202, "getCCFromYesOrMaybeCP U+0327");
    const auto getFcd16 = _ZNK6icu_6815Normalizer2Impl8getFCD16Ei_nid_postfix;
    const auto fromNormData = _ZNK6icu_6815Normalizer2Impl20getFCD16FromNormDataEi_nid_postfix;
    struct Case {
        std::int32_t c;
        std::uint16_t fcd16;
    };
    for (const Case& item : {Case{'A', 0}, Case{0x301, 0xe6e6}, Case{0x316, 0xdcdc}, Case{0xc0, 0x00e6}, Case{0x344, 0xe6e6},
                             Case{0x1e08, 0x00e6}, Case{0xac00, 0}, Case{0xac01, 0}, Case{0x4e00, 0}}) {
        ExpectAt(getFcd16(impl, item.c) == item.fcd16, "getFCD16", item.c);
        ExpectAt(fromNormData(impl, item.c) == item.fcd16, "getFCD16FromNormData", item.c);
        ExpectAt(_ZNK6icu_6815Normalizer2Impl10isFCDInertEi_nid_postfix(impl, item.c) == (item.fcd16 <= 1 ? 1 : 0), "isFCDInert", item.c);
        ExpectAt(_ZNK6icu_6815Normalizer2Impl20hasFCDBoundaryBeforeEi_nid_postfix(impl, item.c) == ((item.fcd16 >> 8) == 0 ? 1 : 0),
                 "hasFCDBoundaryBefore", item.c);
        ExpectAt(_ZNK6icu_6815Normalizer2Impl19hasFCDBoundaryAfterEi_nid_postfix(impl, item.c) ==
                     ((item.fcd16 & 0xff) == 0 || item.fcd16 <= 1 ? 1 : 0),
                 "hasFCDBoundaryAfter", item.c);
    }
    ExpectInt(_ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(impl, 'A'), 0,
              "singleLeadMightHaveNonZeroFCD16 A");
    ExpectInt(_ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(impl, 0x301), 1,
              "singleLeadMightHaveNonZeroFCD16 U+0301");
    ExpectInt(_ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(impl, 0xc0), 1,
              "singleLeadMightHaveNonZeroFCD16 U+00C0");
    for (std::int32_t c = 0; c <= 0xffff; ++c) {
        if (_ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(impl, c) != 0 || (c >= 0xd800 && c <= 0xdbff))
            continue;
        ExpectAt(getFcd16(impl, c) == 0, "getFCD16 where no non-zero FCD16 is possible", c);
    }
    ExpectThrow<std::invalid_argument>(
        [&] { _ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(impl, 0x10000); },
        "singleLeadMightHaveNonZeroFCD16 above the BMP");
    ExpectThrow<std::invalid_argument>([&] { _ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(impl, -1); },
                                       "singleLeadMightHaveNonZeroFCD16 negative");
}

void TestInertness(const Icu::Normalizer2Impl* impl) {
    const auto decompInert = _ZNK6icu_6815Normalizer2Impl13isDecompInertEi_nid_postfix;
    ExpectInt(decompInert(impl, 'A'), 1, "isDecompInert A");
    ExpectInt(decompInert(impl, 0x4e00), 1, "isDecompInert U+4E00");
    ExpectInt(decompInert(impl, 0x301), 0, "isDecompInert U+0301");
    ExpectInt(decompInert(impl, 0xc0), 0, "isDecompInert U+00C0");
    ExpectInt(decompInert(impl, 0xac00), 0, "isDecompInert U+AC00");
    const auto compInert = _ZNK6icu_6815Normalizer2Impl11isCompInertEia_nid_postfix;
    for (std::int8_t onlyContiguous : {std::int8_t{0}, std::int8_t{1}}) {
        ExpectInt(compInert(impl, '1', onlyContiguous), 1, "isCompInert 1");
        ExpectInt(compInert(impl, 0x4e00, onlyContiguous), 1, "isCompInert U+4E00");
        ExpectInt(compInert(impl, 'A', onlyContiguous), 0, "isCompInert A");
        ExpectInt(compInert(impl, 0x301, onlyContiguous), 0, "isCompInert U+0301");
        ExpectInt(compInert(impl, 0x1100, onlyContiguous), 0, "isCompInert U+1100");
    }
}

void TestCanonSegmentStarter(const Icu::Normalizer2Impl* impl) {
    const auto starter = _ZNK6icu_6815Normalizer2Impl21isCanonSegmentStarterEi_nid_postfix;
    ExpectInt(starter(impl, 'A'), 1, "isCanonSegmentStarter A");
    ExpectInt(starter(impl, 0xc0), 1, "isCanonSegmentStarter U+00C0");
    ExpectInt(starter(impl, 0x301), 0, "isCanonSegmentStarter U+0301");
    ExpectInt(starter(impl, 0x1161), 0, "isCanonSegmentStarter U+1161");
}

void TestNullImpl() {
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl21getCCFromYesOrMaybeCPEi_nid_postfix(nullptr, 0x301); },
                                       "getCCFromYesOrMaybeCP null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl8getFCD16Ei_nid_postfix(nullptr, 0x301); }, "getFCD16 null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl20getFCD16FromNormDataEi_nid_postfix(nullptr, 0x301); },
                                       "getFCD16FromNormData null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl19hasFCDBoundaryAfterEi_nid_postfix(nullptr, 0x301); },
                                       "hasFCDBoundaryAfter null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl20hasFCDBoundaryBeforeEi_nid_postfix(nullptr, 0x301); },
                                       "hasFCDBoundaryBefore null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl11isCompInertEia_nid_postfix(nullptr, 0x301, 0); },
                                       "isCompInert null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl13isDecompInertEi_nid_postfix(nullptr, 0x301); },
                                       "isDecompInert null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl10isFCDInertEi_nid_postfix(nullptr, 0x301); },
                                       "isFCDInert null");
    ExpectThrow<std::invalid_argument>(
        [] { _ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(nullptr, 0x301); },
        "singleLeadMightHaveNonZeroFCD16 null");
    ExpectThrow<std::invalid_argument>([] { _ZNK6icu_6815Normalizer2Impl21isCanonSegmentStarterEi_nid_postfix(nullptr, 0x301); },
                                       "isCanonSegmentStarter null");
}

}

int main() {
    TestHangulPredicates();
    TestHangulDecomposition();
    for (const auto* impl : {NfcImpl(), NfkcImpl()}) {
        TestCombiningClassAndFcd(impl);
        TestInertness(impl);
    }
    TestCanonSegmentStarter(NfcImpl());
    TestNullImpl();
    std::puts("normalizer2 impl query tests passed");
    return 0;
}
