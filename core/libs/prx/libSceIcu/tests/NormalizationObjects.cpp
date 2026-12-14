#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t ModeNone = 1;
constexpr std::int32_t ModeNfd = 2;
constexpr std::int32_t ModeNfkd = 3;
constexpr std::int32_t ModeNfc = 4;
constexpr std::int32_t ModeNfkc = 5;
constexpr std::int32_t ModeFcd = 6;
constexpr std::int32_t Unicode32Option = 0x20;
constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr int LengthShift = 5;
constexpr std::int32_t StackCapacity = 27;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "%s returned %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

struct GuestUnicodeString {
    GuestUnicodeString() {
        ResetEmpty();
    }

    explicit GuestUnicodeString(const std::u16string& text) {
        ResetEmpty();
        Set(text);
    }

    ~GuestUnicodeString() {
        ReleaseHeap();
    }

    GuestUnicodeString(const GuestUnicodeString&) = delete;
    GuestUnicodeString& operator=(const GuestUnicodeString&) = delete;

    Icu::UnicodeString* Ptr() {
        return reinterpret_cast<Icu::UnicodeString*>(raw);
    }

    const Icu::UnicodeString* Ptr() const {
        return reinterpret_cast<const Icu::UnicodeString*>(raw);
    }

    std::int16_t Flags() const {
        std::int16_t flags = 0;
        std::memcpy(&flags, raw + 8, sizeof(flags));
        return flags;
    }

    bool IsBogusState() const {
        return (Flags() & IsBogus) != 0;
    }

    void Set(const std::u16string& text) {
        ReleaseHeap();
        ResetEmpty();
        const std::int32_t len = static_cast<std::int32_t>(text.size());
        if (len <= StackCapacity) {
            const auto flags = static_cast<std::int16_t>(UsingStackBuffer | (len << LengthShift));
            std::memcpy(raw + 8, &flags, sizeof(flags));
            if (len > 0) std::memcpy(raw + 10, text.data(), text.size() * sizeof(char16_t));
            return;
        }
        const std::size_t bytes = sizeof(std::int32_t) + (text.size() + 1) * sizeof(char16_t);
        auto* mem = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
        Expect(mem != nullptr, "alloc test string");
        *mem = 1;
        auto* arr = reinterpret_cast<char16_t*>(mem + 1);
        std::memcpy(arr, text.data(), text.size() * sizeof(char16_t));
        std::memcpy(raw + 24, &arr, sizeof(arr));
        std::memcpy(raw + 16, &len, sizeof(len));
        if (len <= 0x3ff) {
            const auto flags = static_cast<std::int16_t>(RefCounted | (len << LengthShift));
            std::memcpy(raw + 8, &flags, sizeof(flags));
        } else {
            const auto flags = static_cast<std::int16_t>(RefCounted | static_cast<std::int16_t>(0xffe0));
            std::memcpy(raw + 8, &flags, sizeof(flags));
            std::memcpy(raw + 12, &len, sizeof(len));
        }
    }

    std::u16string Str() const {
        const std::int16_t flags = Flags();
        if (flags & IsBogus) return {};
        std::int32_t len = flags >= 0 ? (flags >> LengthShift) : 0;
        if (flags < 0) std::memcpy(&len, raw + 12, sizeof(len));
        if (len <= 0) return {};
        std::u16string out(static_cast<std::size_t>(len), u'\0');
        if (flags & UsingStackBuffer) {
            std::memcpy(out.data(), raw + 10, out.size() * sizeof(char16_t));
        } else {
            const char16_t* arr = nullptr;
            std::memcpy(&arr, raw + 24, sizeof(arr));
            std::memcpy(out.data(), arr, out.size() * sizeof(char16_t));
        }
        return out;
    }

    void ExpectEq(const std::u16string& expected, const char* what) const {
        Expect(!IsBogusState(), what);
        const std::u16string actual = Str();
        if (actual == expected) return;
        std::fprintf(stderr, "%s mismatch: len=%zu expected=%zu\n", what, actual.size(), expected.size());
        std::abort();
    }

    alignas(8) unsigned char raw[64]{};

private:
    void ResetEmpty() {
        std::memset(raw, 0, sizeof(raw));
        const std::int16_t flags = UsingStackBuffer;
        std::memcpy(raw + 8, &flags, sizeof(flags));
    }

    void ReleaseHeap() {
        const std::int16_t flags = Flags();
        if (!(flags & RefCounted)) return;
        char16_t* arr = nullptr;
        std::memcpy(&arr, raw + 24, sizeof(arr));
        if (!arr) return;
        auto* cnt = reinterpret_cast<std::int32_t*>(arr) - 1;
        if (__atomic_fetch_sub(cnt, 1, __ATOMIC_ACQ_REL) == 1) uprv_free_nid_postfix(cnt);
    }
};

struct GuestReorderingRaw {
    const Icu::Normalizer2Impl* impl;
    Icu::UnicodeString* str;
    char16_t* start;
    char16_t* reorderStart;
    char16_t* limit;
    std::int32_t remainingCapacity;
    std::uint8_t lastCC;
    char16_t* codePointStart;
    char16_t* codePointLimit;
};

static_assert(sizeof(GuestReorderingRaw) == 64);

struct GuestReorderingHolder {
    Icu::ReorderingBuffer* Ptr() {
        return reinterpret_cast<Icu::ReorderingBuffer*>(&raw);
    }

    const Icu::ReorderingBuffer* Ptr() const {
        return reinterpret_cast<const Icu::ReorderingBuffer*>(&raw);
    }

    GuestReorderingRaw raw{};
};

template <typename TException, typename TFunc>
void ExpectThrow(TFunc fn, const char* what) {
    try {
        fn();
    } catch (const TException&) {
        return;
    }
    Expect(false, what);
}

const Icu::Normalizer2Impl* NfcImpl() {
    std::int32_t err = Success;
    const auto* impl = _ZN6icu_6818Normalizer2Factory10getNFCImplER10UErrorCode_nid_postfix(&err);
    ExpectInt(err, Success, "getNFCImpl status");
    Expect(impl != nullptr, "getNFCImpl");
    return impl;
}

const Icu::Normalizer2Impl* NfkcImpl() {
    std::int32_t err = Success;
    const auto* impl = _ZN6icu_6818Normalizer2Factory11getNFKCImplER10UErrorCode_nid_postfix(&err);
    ExpectInt(err, Success, "getNFKCImpl status");
    Expect(impl != nullptr, "getNFKCImpl");
    return impl;
}

void TestReorderingBuffer() {
    const auto* impl = NfcImpl();
    {
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), impl, dest.Ptr(), &err);
        ExpectInt(err, Success, "ReorderingBuffer C1");
        Expect(buf.raw.start != nullptr, "C1 start");
        ExpectInt(buf.raw.remainingCapacity, StackCapacity, "C1 stack cap");

        const std::u16string hello = u"abc";
        ExpectInt(_ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
                      buf.Ptr(), hello.data(), hello.data() + hello.size(), &err),
                  1, "appendZeroCC range");
        ExpectInt(err, Success, "appendZeroCC range err");
        ExpectInt(_ZN6icu_6816ReorderingBuffer12appendZeroCCEiR10UErrorCode_nid_postfix(buf.Ptr(), 0x1F600, &err), 1,
                  "appendZeroCC cp");
        ExpectInt(err, Success, "appendZeroCC cp err");

        const std::u16string expectedU16 = u"abc\U0001F600";
        ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
                      buf.Ptr(), expectedU16.data(), expectedU16.data() + expectedU16.size()),
                  1, "equals u16 match");
        const std::string expectedU8 = "abc\xF0\x9F\x98\x80";
        ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKhS2__nid_postfix(
                      buf.Ptr(), reinterpret_cast<const std::uint8_t*>(expectedU8.data()),
                      reinterpret_cast<const std::uint8_t*>(expectedU8.data() + expectedU8.size())),
                  1, "equals u8 match");
        const std::u16string otherU16 = u"abd";
        ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
                      buf.Ptr(), otherU16.data(), otherU16.data() + otherU16.size()),
                  0, "equals u16 mismatch");

        _ZN6icu_6816ReorderingBuffer12removeSuffixEi_nid_postfix(buf.Ptr(), 2);
        ExpectInt(buf.raw.limit - buf.raw.start, 3, "removeSuffix length");

        const std::u16string marks = u"\u0327\u0301";
        ExpectInt(_ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
                      buf.Ptr(), marks.data(), 2, 1, 202, 230, &err),
                  1, "append ordered");
        ExpectInt(_ZN6icu_6816ReorderingBuffer19appendSupplementaryEihR10UErrorCode_nid_postfix(
                      buf.Ptr(), 0x1D167, 216, &err),
                  1, "appendSupplementary reordered");
        ExpectInt(err, Success, "appendSupplementary err");

        buf.raw.codePointStart = buf.raw.limit;
        ExpectInt(_ZN6icu_6816ReorderingBuffer10previousCCEv_nid_postfix(buf.Ptr()), 230, "previousCC last");
        _ZN6icu_6816ReorderingBuffer12skipPreviousEv_nid_postfix(buf.Ptr());
        Expect(buf.raw.codePointStart < buf.raw.codePointLimit, "skipPrevious moved");

        ExpectInt(_ZN6icu_6816ReorderingBuffer6resizeEiR10UErrorCode_nid_postfix(buf.Ptr(), 16, &err), 1, "resize");
        ExpectInt(err, Success, "resize err");
        Expect(buf.raw.remainingCapacity >= 200, "resize grew to >= 256");

        _ZN6icu_6816ReorderingBuffer6removeEv_nid_postfix(buf.Ptr());
        Expect(buf.raw.start != nullptr, "remove keeps valid start");
        Expect(buf.raw.limit == buf.raw.start, "remove cleared buffer");

        const std::u16string baseAndTop = u"a\u0301";
        ExpectInt(_ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
                      buf.Ptr(), baseAndTop.data(), 2, 1, 0, 230, &err),
                  1, "append baseAndTop");
        _ZN6icu_6816ReorderingBuffer6insertEih_nid_postfix(buf.Ptr(), 0x0323, 220);
        const std::u16string expectedInserted = u"a\u0323\u0301";
        ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
                      buf.Ptr(), expectedInserted.data(), expectedInserted.data() + expectedInserted.size()),
                  1, "insert reordered ccc 220 before 230");

        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(expectedInserted, "C1/D1 flushed string");
    }

    {
        GuestUnicodeString dest(u"a\u0301");
        GuestReorderingHolder buf;
        buf.raw.impl = impl;
        buf.raw.str = dest.Ptr();
        std::int32_t err = Success;
        ExpectInt(_ZN6icu_6816ReorderingBuffer4initEiR10UErrorCode_nid_postfix(buf.Ptr(), 16, &err), 1, "init");
        ExpectInt(err, Success, "init err");
        ExpectInt(buf.raw.limit - buf.raw.start, 2, "init preserved length");
        ExpectInt(buf.raw.lastCC, 230, "init lastCC");
        _ZN6icu_6816ReorderingBufferD2Ev(buf.Ptr());
        dest.ExpectEq(u"a\u0301", "init/D2 preserved content");
    }

    {
        GuestUnicodeString openStr;
        GuestReorderingHolder buf1;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC2ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf1.Ptr(), impl, openStr.Ptr(), &err);
        ExpectInt(err, Success, "C2 opened string");
        GuestReorderingHolder buf2;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf2.Ptr(), impl, openStr.Ptr(), &err);
        ExpectInt(err, MemoryAllocationError, "double getBuffer fails cleanly");
        Expect(buf2.raw.start == nullptr, "failed C1 start is null");
        _ZN6icu_6816ReorderingBufferD2Ev(buf2.Ptr());
        _ZN6icu_6816ReorderingBufferD1Ev(buf1.Ptr());
    }
}

void TestNormalizer2ImplMethods() {
    const auto* nfc = NfcImpl();
    const auto* nfkc = NfkcImpl();
    std::int32_t err = Success;

    {
        const GuestUnicodeString src(u"\u00E9\uD55C");
        GuestUnicodeString dest;
        auto* ret = _ZNK6icu_6815Normalizer2Impl9decomposeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
            nfc, src.Ptr(), dest.Ptr(), &err);
        Expect(ret == dest.Ptr(), "decompose UnicodeString return pointer");
        ExpectInt(err, Success, "decompose UnicodeString err");
        dest.ExpectEq(u"e\u0301\u1112\u1161\u11AB", "decompose UnicodeString result");

        GuestUnicodeString same(u"abc");
        _ZNK6icu_6815Normalizer2Impl9decomposeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
            nfc, same.Ptr(), same.Ptr(), &err);
        ExpectInt(err, IllegalArgument, "decompose aliasing error");
        Expect(same.IsBogusState(), "decompose aliasing sets bogus");
    }

    err = Success;
    {
        const std::u16string src = u"\u00C5";
        GuestUnicodeString dest;
        _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_RNS_13UnicodeStringEiR10UErrorCode_nid_postfix(
            nfc, src.c_str(), nullptr, dest.Ptr(), -1, &err);
        ExpectInt(err, Success, "decompose NUL range->UnicodeString err");
        dest.ExpectEq(u"A\u030A", "decompose A-ring");
    }

    {
        const std::u16string qcInput = u"abc\u00E9";
        const char16_t* stop =
            _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, qcInput.data(), qcInput.data() + qcInput.size(), nullptr, &err);
        ExpectInt(err, Success, "decompose qc err");
        Expect(stop == qcInput.data() + 3, "decompose qc boundary before e-acute");

        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        const char16_t* done =
            _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, qcInput.data(), qcInput.data() + qcInput.size(), buf.Ptr(), &err);
        Expect(done == qcInput.data() + qcInput.size(), "decompose buffer end");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(u"abce\u0301", "decompose buffer output");
    }

    {
        const std::u16string prefix = u"A\u0323";
        const std::u16string suffix = u"\u0301B";
        GuestUnicodeString dest;
        GuestUnicodeString safeMiddle;
        GuestReorderingHolder buf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        _ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
            buf.Ptr(), prefix.data(), prefix.data() + prefix.size(), &err);
        _ZNK6icu_6815Normalizer2Impl18decomposeAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
            nfc, suffix.data(), suffix.data() + suffix.size(), 1, safeMiddle.Ptr(), buf.Ptr(), &err);
        ExpectInt(err, Success, "decomposeAndAppend err");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(u"A\u0323\u0301B", "decomposeAndAppend result");
    }

    {
        const std::u16string u16 = u"\u00E9";
        GuestUnicodeString dest16;
        GuestReorderingHolder buf16;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf16.Ptr(), nfc, dest16.Ptr(), &err);
        const char16_t* p16 =
            _ZNK6icu_6815Normalizer2Impl14decomposeShortEPKDsS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, u16.data(), u16.data() + u16.size(), 0, 0, buf16.Ptr(), &err);
        Expect(p16 == u16.data() + u16.size(), "decomposeShort u16 ptr");
        _ZN6icu_6816ReorderingBufferD1Ev(buf16.Ptr());
        dest16.ExpectEq(u"e\u0301", "decomposeShort u16");

        const std::uint8_t u8[] = {0xC3, 0xA9};
        GuestUnicodeString dest8;
        GuestReorderingHolder buf8;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf8.Ptr(), nfc, dest8.Ptr(), &err);
        const std::uint8_t* p8 =
            _ZNK6icu_6815Normalizer2Impl14decomposeShortEPKhS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, u8, u8 + sizeof(u8), 0, 0, buf8.Ptr(), &err);
        Expect(p8 == u8 + sizeof(u8), "decomposeShort u8 ptr");
        _ZN6icu_6816ReorderingBufferD1Ev(buf8.Ptr());
        dest8.ExpectEq(u"e\u0301", "decomposeShort u8");

        GuestUnicodeString destCp;
        GuestReorderingHolder bufCp;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            bufCp.Ptr(), nfkc, destCp.Ptr(), &err);
        ExpectInt(_ZNK6icu_6815Normalizer2Impl9decomposeEitRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                      nfkc, u'A', 0, bufCp.Ptr(), &err),
                  1, "decompose char inert BMP");
        ExpectInt(_ZNK6icu_6815Normalizer2Impl9decomposeEitRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                      nfkc, 0x1F600, 0, bufCp.Ptr(), &err),
                  1, "decompose char inert supp");
        _ZN6icu_6816ReorderingBufferD1Ev(bufCp.Ptr());
        destCp.ExpectEq(u"A\U0001F600", "decompose char output");
    }

    {
        const std::u16string decomp = u"e\u0301";
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        ExpectInt(_ZNK6icu_6815Normalizer2Impl7composeEPKDsS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                      nfc, decomp.data(), decomp.data() + decomp.size(), 0, 1, buf.Ptr(), &err),
                  1, "compose doCompose=1");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(u"\u00E9", "compose e+acute -> e-acute");

        GuestUnicodeString prefixDest;
        GuestUnicodeString safeMiddle;
        GuestReorderingHolder appendBuf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            appendBuf.Ptr(), nfc, prefixDest.Ptr(), &err);
        const std::u16string base = u"e";
        _ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
            appendBuf.Ptr(), base.data(), base.data() + base.size(), &err);
        const std::u16string mark = u"\u0301";
        _ZNK6icu_6815Normalizer2Impl16composeAndAppendEPKDsS2_aaRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
            nfc, mark.data(), mark.data() + mark.size(), 1, 0, safeMiddle.Ptr(), appendBuf.Ptr(), &err);
        ExpectInt(err, Success, "composeAndAppend err");
        _ZN6icu_6816ReorderingBufferD1Ev(appendBuf.Ptr());
        prefixDest.ExpectEq(u"\u00E9", "composeAndAppend result");
    }

    {
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        const std::u16string input = u"a\u0302";
        _ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
            buf.Ptr(), input.data(), 2, 1, 0, 230, &err);
        _ZNK6icu_6815Normalizer2Impl9recomposeERNS_16ReorderingBufferEia_nid_postfix(nfc, buf.Ptr(), 0, 0);
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(u"\u00E2", "recompose a+circumflex");
    }

    {
        const std::u16string nonFcd = u"\u00C5\u0323";
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        const char16_t* p = _ZNK6icu_6815Normalizer2Impl7makeFCDEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
            nfc, nonFcd.data(), nonFcd.data() + nonFcd.size(), buf.Ptr(), &err);
        Expect(p == nonFcd.data() + nonFcd.size(), "makeFCD end ptr");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(u"A\u0323\u030A", "makeFCD reordered");

        const std::u16string initPart = u"a\u0301";
        const std::u16string appendPart = u"\u0323";
        GuestUnicodeString fcdDest;
        GuestUnicodeString safeMid;
        GuestReorderingHolder fcdBuf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            fcdBuf.Ptr(), nfc, fcdDest.Ptr(), &err);
        _ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
            fcdBuf.Ptr(), initPart.data(), 2, 1, 0, 230, &err);
        _ZNK6icu_6815Normalizer2Impl16makeFCDAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
            nfc, appendPart.data(), appendPart.data() + appendPart.size(), 1, safeMid.Ptr(), fcdBuf.Ptr(), &err);
        _ZN6icu_6816ReorderingBufferD1Ev(fcdBuf.Ptr());
        fcdDest.ExpectEq(u"a\u0323\u0301", "makeFCDAndAppend reordered");
    }

    {
        const std::u16string low = u"abc\u00E9";
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        const char16_t* stopped =
            _ZNK6icu_6815Normalizer2Impl30copyLowPrefixFromNulTerminatedEPKDsiPNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, low.c_str(), 0xC0, buf.Ptr(), &err);
        Expect(stopped == low.c_str() + 3, "copyLowPrefixFromNulTerminated stop pos");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(u"abc", "copyLowPrefixFromNulTerminated copied prefix");

        ExpectInt(_ZNK6icu_6815Normalizer2Impl13getCanonValueEi_nid_postfix(nfc, u'a') >= 0, 1,
                  "getCanonValue starter");
    }
}

void TestNormalizerStatic() {
    std::int32_t err = Success;
    {
        GuestUnicodeString src(u"\uFB01le e\u0301");
        GuestUnicodeString out;
        _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), ModeNfkc, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::normalize NFKC err");
        out.ExpectEq(u"file \u00E9", "Normalizer::normalize NFKC");

        _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), ModeNfd, 0, src.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::normalize aliasing err");
        src.ExpectEq(u"\uFB01le e\u0301", "Normalizer::normalize aliasing NFD");

        GuestUnicodeString postU32(u"\u3250");
        _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
            postU32.Ptr(), ModeNfkc, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::normalize NFKC without U32 err");
        out.ExpectEq(u"PTE", "Normalizer::normalize NFKC expands U+3250");

        _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
            postU32.Ptr(), ModeNfkc, Unicode32Option, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::normalize NFKC+U32 err");
        out.ExpectEq(u"\u3250", "Normalizer::normalize NFKC+U32 preserves U+3250");

        GuestUnicodeString u32(u"\u1E9B\u0323");
        _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
            u32.Ptr(), ModeNone, Unicode32Option, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::normalize NONE+U32 err");
        out.ExpectEq(u"\u1E9B\u0323", "Normalizer::normalize NONE+U32 unchanged");

        _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
            u32.Ptr(), ModeFcd, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::normalize FCD err");
        Expect(!out.IsBogusState(), "Normalizer::normalize FCD non-bogus");

        _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), ModeNfkd, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::normalize NFKD err");
        out.ExpectEq(u"file e\u0301", "Normalizer::normalize NFKD");
    }

    {
        GuestUnicodeString src(u"\u212B \uFB01 e\u0301");
        GuestUnicodeString out;
        _ZN6icu_6810Normalizer7composeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), 0, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::compose canonical err");
        out.ExpectEq(u"\u00C5 \uFB01 \u00E9", "Normalizer::compose canonical");

        _ZN6icu_6810Normalizer7composeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), 1, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::compose compat err");
        out.ExpectEq(u"\u00C5 fi \u00E9", "Normalizer::compose NFKC");
    }

    {
        GuestUnicodeString src(u"\u00E9 \uFB01");
        GuestUnicodeString out;
        _ZN6icu_6810Normalizer9decomposeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), 0, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::decompose NFD err");
        out.ExpectEq(u"e\u0301 \uFB01", "Normalizer::decompose NFD");

        _ZN6icu_6810Normalizer9decomposeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), 1, 0, out.Ptr(), &err);
        ExpectInt(err, Success, "Normalizer::decompose NFKD err");
        out.ExpectEq(u"e\u0301 fi", "Normalizer::decompose NFKD");
    }

    {
        GuestUnicodeString left(u"Cafe");
        GuestUnicodeString right(u"\u0301!");
        GuestUnicodeString result;
        auto* ret =
            _ZN6icu_6810Normalizer11concatenateERKNS_13UnicodeStringES3_RS1_18UNormalizationModeiR10UErrorCode_nid_postfix(
                left.Ptr(), right.Ptr(), result.Ptr(), ModeNfc, 0, &err);
        Expect(ret == result.Ptr(), "Normalizer::concatenate return ptr");
        ExpectInt(err, Success, "Normalizer::concatenate err");
        result.ExpectEq(u"Caf\u00E9!", "Normalizer::concatenate NFC");

        _ZN6icu_6810Normalizer11concatenateERKNS_13UnicodeStringES3_RS1_18UNormalizationModeiR10UErrorCode_nid_postfix(
            left.Ptr(), right.Ptr(), right.Ptr(), ModeNfc, 0, &err);
        ExpectInt(err, Success, "Normalizer::concatenate right==result err");
        right.ExpectEq(u"Caf\u00E9!", "Normalizer::concatenate right==result");
    }

    {
        const auto* nfc = NfcImpl();
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        ExpectThrow<std::invalid_argument>(
            [&] {
                _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
                    nullptr, nfc, dest.Ptr(), &err);
            },
            "null ReorderingBuffer throws");
        ExpectThrow<std::invalid_argument>(
            [&] {
                _ZNK6icu_6815Normalizer2Impl13getCanonValueEi_nid_postfix(nullptr, 'a');
            },
            "null impl in getCanonValue throws");
        ExpectThrow<std::invalid_argument>(
            [&] {
                _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
                    nullptr, ModeNfc, 0, dest.Ptr(), &err);
            },
            "null source in Normalizer::normalize throws");
        (void)buf;
    }
}

void TestHeapGrowthNormalization() {
    std::u16string longInput;
    for (int i = 0; i < 40; ++i) {
        longInput += u"e\u0301";
    }
    GuestUnicodeString src(longInput);
    GuestUnicodeString dst;
    std::int32_t err = Success;
    _ZN6icu_6810Normalizer7composeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
        src.Ptr(), 0, 0, dst.Ptr(), &err);
    ExpectInt(err, Success, "long heap string compose err");
    dst.ExpectEq(std::u16string(40, u'\u00E9'), "long heap string compose result");
}

void* APS5_VABI PassAllocate(const void*, std::size_t size) {
    return std::malloc(size);
}

void* APS5_VABI FailAllocate(const void*, std::size_t) {
    return nullptr;
}

void* APS5_VABI PassReallocate(const void*, void* ptr, std::size_t size) {
    return std::realloc(ptr, size);
}

void APS5_VABI PassFree(const void*, void* ptr) {
    std::free(ptr);
}

void TestGuestAllocationFailure() {
    const auto* nfc = NfcImpl();
    const std::u16string longInput(40, u'\u00E9');
    std::int32_t setupErr = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, PassAllocate, PassReallocate, PassFree, &setupErr);
    ExpectInt(setupErr, Success, "install pass allocator");
    GuestUnicodeString src(longInput);
    u_setMemoryFunctions_nid_postfix(nullptr, FailAllocate, PassReallocate, PassFree, &setupErr);
    ExpectInt(setupErr, Success, "install failing allocator");

    {
        GuestUnicodeString dst;
        std::int32_t err = Success;
        _ZN6icu_6810Normalizer7composeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
            src.Ptr(), 0, 0, dst.Ptr(), &err);
        ExpectInt(err, MemoryAllocationError, "compose overflow propagates allocation error");
        Expect(dst.IsBogusState(), "compose overflow marks destination bogus");
    }

    {
        GuestUnicodeString dst;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dst.Ptr(), &err);
        ExpectInt(err, Success, "C1 on stack fits");
        const std::u16string twentySeven(27, u'a');
        ExpectInt(_ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
                      buf.Ptr(), twentySeven.data(), twentySeven.data() + twentySeven.size(), &err),
                  1, "fill 27 stack units");
        ExpectInt(_ZN6icu_6816ReorderingBuffer12appendZeroCCEiR10UErrorCode_nid_postfix(buf.Ptr(), u'b', &err), 0,
                  "scalar appendZeroCC returns false on guest OOM");
        ExpectInt(err, MemoryAllocationError, "scalar appendZeroCC sets allocation error");
        Expect(buf.raw.start == nullptr, "failed Sync clears buffer start");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        Expect(dst.IsBogusState(), "failed Sync marks destination bogus");
    }

    {
        const std::u16string buffered = std::u16string(1, u'a') + std::u16string(30, u'\u0301');
        u_setMemoryFunctions_nid_postfix(nullptr, PassAllocate, PassReallocate, PassFree, &setupErr);
        ExpectInt(setupErr, Success, "restore allocator for safeMiddle test");
        GuestUnicodeString dst;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dst.Ptr(), &err);
        ExpectInt(err, Success, "C1 for safeMiddle OOM");
        ExpectInt(_ZN6icu_6816ReorderingBuffer6resizeEiR10UErrorCode_nid_postfix(buf.Ptr(), 64, &err), 1,
                  "pre-grow buffer for safeMiddle OOM");
        ExpectInt(_ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
                      buf.Ptr(), buffered.data(), static_cast<std::int32_t>(buffered.size()), 0, 0, 230, &err),
                  1, "fill buffer before safeMiddle OOM");

        u_setMemoryFunctions_nid_postfix(nullptr, FailAllocate, PassReallocate, PassFree, &setupErr);
        ExpectInt(setupErr, Success, "install failing allocator for safeMiddle");
        const std::u16string dot = u"\u0323";

        {
            GuestUnicodeString middle;
            std::int32_t appendErr = Success;
            _ZNK6icu_6815Normalizer2Impl18decomposeAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, dot.data(), dot.data() + dot.size(), 1, middle.Ptr(), buf.Ptr(), &appendErr);
            ExpectInt(appendErr, MemoryAllocationError, "decomposeAndAppend reports safeMiddle OOM");
            Expect(middle.IsBogusState(), "decomposeAndAppend marks safeMiddle bogus");
            ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
                          buf.Ptr(), buffered.data(), buffered.data() + buffered.size()),
                      1, "decomposeAndAppend preserves original buffer on safeMiddle OOM");
        }
        {
            GuestUnicodeString middle;
            std::int32_t appendErr = Success;
            _ZNK6icu_6815Normalizer2Impl16composeAndAppendEPKDsS2_aaRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, dot.data(), dot.data() + dot.size(), 1, 1, middle.Ptr(), buf.Ptr(), &appendErr);
            ExpectInt(appendErr, MemoryAllocationError, "composeAndAppend reports safeMiddle OOM");
            Expect(middle.IsBogusState(), "composeAndAppend marks safeMiddle bogus");
            ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
                          buf.Ptr(), buffered.data(), buffered.data() + buffered.size()),
                      1, "composeAndAppend preserves original buffer on safeMiddle OOM");
        }
        {
            GuestUnicodeString middle;
            std::int32_t appendErr = Success;
            _ZNK6icu_6815Normalizer2Impl16makeFCDAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, dot.data(), dot.data() + dot.size(), 1, middle.Ptr(), buf.Ptr(), &appendErr);
            ExpectInt(appendErr, MemoryAllocationError, "makeFCDAndAppend reports safeMiddle OOM");
            Expect(middle.IsBogusState(), "makeFCDAndAppend marks safeMiddle bogus");
            ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
                          buf.Ptr(), buffered.data(), buffered.data() + buffered.size()),
                      1, "makeFCDAndAppend preserves original buffer on safeMiddle OOM");
        }

        u_setMemoryFunctions_nid_postfix(nullptr, PassAllocate, PassReallocate, PassFree, &setupErr);
        ExpectInt(setupErr, Success, "restore allocator after safeMiddle OOM");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dst.ExpectEq(buffered, "safeMiddle OOM keeps original string intact");
    }

    u_setMemoryFunctions_nid_postfix(nullptr, FailAllocate, PassReallocate, PassFree, &setupErr);
    ExpectInt(setupErr, Success, "reinstall failing allocator");

    {
        GuestUnicodeString dst;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dst.Ptr(), &err);
        ExpectInt(err, Success, "C1 on stack for decomposeShort");
        const std::u16string forty(40, u'x');
        const char16_t* pos =
            _ZNK6icu_6815Normalizer2Impl14decomposeShortEPKDsS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, forty.data(), forty.data() + forty.size(), 0, 0, buf.Ptr(), &err);
        Expect(pos == nullptr, "decomposeShort returns null on guest OOM");
        ExpectInt(err, MemoryAllocationError, "decomposeShort sets allocation error");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
    }

    {
        GuestUnicodeString dst;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dst.Ptr(), &err);
        const std::u16string forty(40, u'x');
        const char16_t* pos =
            _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
                nfc, forty.data(), forty.data() + forty.size(), buf.Ptr(), &err);
        Expect(pos == forty.data(), "decompose returns src cursor on guest OOM");
        ExpectInt(err, MemoryAllocationError, "decompose sets allocation error");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
    }

    u_setMemoryFunctions_nid_postfix(nullptr, PassAllocate, PassReallocate, PassFree, &setupErr);
    ExpectInt(setupErr, Success, "restore allocator");
}

struct SharedTrackContext {
    void* target = nullptr;
    std::atomic<int> freeCount{0};
};

void* APS5_VABI TrackedAllocate(const void*, std::size_t size) {
    return std::malloc(size);
}

void* APS5_VABI TrackedReallocate(const void*, void* ptr, std::size_t size) {
    return std::realloc(ptr, size);
}

void APS5_VABI TrackedFree(const void* context, void* ptr) {
    auto* ctx = static_cast<SharedTrackContext*>(const_cast<void*>(context));
    if (ctx && ptr == ctx->target) {
        ctx->freeCount.fetch_add(1, std::memory_order_acq_rel);
    }
    std::free(ptr);
}

void TestSharedRefCountConcurrentRelease() {
    SharedTrackContext track{};
    std::int32_t setupErr = Success;
    u_setMemoryFunctions_nid_postfix(&track, TrackedAllocate, TrackedReallocate, TrackedFree, &setupErr);
    ExpectInt(setupErr, Success, "install tracking allocator");

    const std::u16string initial(32, u'e');
    const std::size_t bytes = sizeof(std::int32_t) + (initial.size() + 1) * sizeof(char16_t);
    auto* mem = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
    Expect(mem != nullptr, "alloc shared array");
    track.target = mem;
    __atomic_store_n(mem, std::int32_t{2}, __ATOMIC_RELEASE);
    auto* arr = reinterpret_cast<char16_t*>(mem + 1);
    std::memcpy(arr, initial.data(), initial.size() * sizeof(char16_t));

    {
        GuestUnicodeString copyA;
        GuestUnicodeString copyB;
        const std::int32_t len = static_cast<std::int32_t>(initial.size());
        const auto flags = static_cast<std::int16_t>(RefCounted | (len << LengthShift));
        for (GuestUnicodeString* copy : {&copyA, &copyB}) {
            std::memcpy(copy->raw + 8, &flags, sizeof(flags));
            std::memcpy(copy->raw + 16, &len, sizeof(len));
            std::memcpy(copy->raw + 24, &arr, sizeof(arr));
        }

        GuestUnicodeString src(u"x");
        std::atomic<int> ready{0};
        auto worker = [&](GuestUnicodeString* target) {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) < 2) {
            }
            std::int32_t err = Success;
            _ZN6icu_6810Normalizer7composeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
                src.Ptr(), 0, 0, target->Ptr(), &err);
            ExpectInt(err, Success, "concurrent shared write err");
            target->ExpectEq(u"x", "concurrent shared write result");
        };
        std::thread t1(worker, &copyA);
        std::thread t2(worker, &copyB);
        t1.join();
        t2.join();
    }

    ExpectInt(track.freeCount.load(std::memory_order_acquire), 1, "shared array freed exactly once");
    u_setMemoryFunctions_nid_postfix(nullptr, PassAllocate, PassReallocate, PassFree, &setupErr);
    ExpectInt(setupErr, Success, "restore allocator after shared refcount test");
}

void TestEdgeCasesFromReview() {
    const auto* nfc = NfcImpl();
    {
        GuestUnicodeString dest(u"abc");
        GuestReorderingHolder buf;
        buf.raw.impl = nfc;
        buf.raw.str = dest.Ptr();
        std::int32_t err = Success;
        ExpectInt(_ZN6icu_6816ReorderingBuffer4initEiR10UErrorCode_nid_postfix(
                      buf.Ptr(), std::numeric_limits<std::int32_t>::max(), &err),
                  0, "init rejects unsatisfiable INT32_MAX capacity");
        ExpectInt(err, MemoryAllocationError, "init INT32_MAX sets allocation error");
        Expect(!dest.IsBogusState(), "init INT32_MAX leaves dest non-bogus");
        dest.ExpectEq(u"abc", "init INT32_MAX leaves dest intact");
    }

    {
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        ExpectInt(err, Success, "C1 for resize INT32_MAX");
        const std::u16string initial = u"hi";
        ExpectInt(_ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
                      buf.Ptr(), initial.data(), initial.data() + initial.size(), &err),
                  1, "append before resize INT32_MAX");
        ExpectInt(_ZN6icu_6816ReorderingBuffer6resizeEiR10UErrorCode_nid_postfix(
                      buf.Ptr(), std::numeric_limits<std::int32_t>::max(), &err),
                  0, "resize rejects unsatisfiable INT32_MAX");
        ExpectInt(err, MemoryAllocationError, "resize INT32_MAX sets allocation error");
        ExpectInt(_ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
                      buf.Ptr(), initial.data(), initial.data() + initial.size()),
                  1, "resize INT32_MAX keeps buffer intact");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(initial, "resize INT32_MAX keeps string intact");
    }

    {
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        ExpectInt(err, Success, "C1 for cursor growth test");
        const std::u16string marks = u"a\u0301";
        ExpectInt(_ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
                      buf.Ptr(), marks.data(), 2, 1, 0, 230, &err),
                  1, "append marks before cursor setup");
        buf.raw.codePointStart = buf.raw.limit;
        ExpectInt(_ZN6icu_6816ReorderingBuffer10previousCCEv_nid_postfix(buf.Ptr()), 230, "establish stale cursor");
        const std::u16string forty(40, u'z');
        ExpectInt(_ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
                      buf.Ptr(), forty.data(), forty.data() + forty.size(), &err),
                  1, "append triggers growth with stale cursor");
        ExpectInt(err, Success, "growth with stale cursor succeeds");
        Expect(buf.raw.codePointStart == nullptr && buf.raw.codePointLimit == nullptr,
               "stale cursors discarded after growth");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
    }

    {
        GuestUnicodeString dest;
        GuestReorderingHolder buf;
        std::int32_t err = Success;
        _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
            buf.Ptr(), nfc, dest.Ptr(), &err);
        ExpectInt(err, Success, "C1 for NUL-terminated makeFCDAndAppend");
        const std::u16string buffered = u"a\u0301";
        ExpectInt(_ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
                      buf.Ptr(), buffered.data(), 2, 0, 0, 230, &err),
                  1, "buffer a+acute before makeFCDAndAppend");
        GuestUnicodeString middle;
        const char16_t* nulTermDot = u"\u0323";
        _ZNK6icu_6815Normalizer2Impl16makeFCDAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
            nfc, nulTermDot, nullptr, 1, middle.Ptr(), buf.Ptr(), &err);
        ExpectInt(err, Success, "NUL-terminated makeFCDAndAppend err");
        _ZN6icu_6816ReorderingBufferD1Ev(buf.Ptr());
        dest.ExpectEq(u"a\u0323\u0301", "NUL-terminated makeFCDAndAppend reorders boundary mark");
    }
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestReorderingBuffer();
    TestNormalizer2ImplMethods();
    TestNormalizerStatic();
    TestHeapGrowthNormalization();
    TestSharedRefCountConcurrentRelease();
    TestGuestAllocationFailure();
    TestEdgeCasesFromReview();
    std::printf("ok\n");
    return 0;
}
