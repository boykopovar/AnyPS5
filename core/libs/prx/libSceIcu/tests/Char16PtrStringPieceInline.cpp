#include "prx/libSceIcu/include/Char16Ptr.hpp"
#include "prx/libSceIcu/include/StringPieceInline.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace {

static_assert(std::is_same_v<decltype(&_ZNK6icu_6811StringPiece6substrEii_nid_postfix),
                             Icu::StringPiece (APS5_VABI*)(const Icu::StringPiece*, std::int32_t, std::int32_t)>);

void Expect(bool condition, const char* what) {
    if (!condition || errno != EDOM) {
        std::fprintf(stderr, "Char16Ptr/StringPiece inline check failed: %s\n", what);
        std::abort();
    }
}

template<typename TCall>
void ExpectInvalid(TCall call, const char* what) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        errno = EDOM;
        return;
    }
    std::fprintf(stderr, "Char16Ptr/StringPiece inline call did not throw: %s\n", what);
    std::abort();
}

void Fill(Icu::StringPiece& value) {
    std::memset(&value, 0xA5, sizeof(value));
}

bool Padding(const Icu::StringPiece& value) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(&value);
    for (std::size_t i = 12; i < sizeof(value); ++i) {
        if (bytes[i] != 0xA5) return false;
    }
    return true;
}

bool Same(const Icu::StringPiece& value, const char* data, std::int32_t length) {
    return value.data == data && value.length == length && Padding(value);
}

bool Same(Icu::StringPiece (APS5_VABI* substr)(const Icu::StringPiece*, std::int32_t, std::int32_t), const Icu::StringPiece& source,
          std::int32_t position, std::int32_t length, const char* data, std::int32_t expected) {
    const auto result = substr(&source, position, length);
    return result.data == data && result.length == expected;
}

void Char16Pointers() {
    char16_t text[] = u"ab";
    auto* units = reinterpret_cast<std::uint16_t*>(text);
    using Mutable = void (APS5_VABI*)(Icu::Char16Ptr*, char16_t*);
    using MutableUnits = void (APS5_VABI*)(Icu::Char16Ptr*, std::uint16_t*);
    using MutableNull = void (APS5_VABI*)(Icu::Char16Ptr*, std::nullptr_t);
    using MutableGet = char16_t* (APS5_VABI*)(const Icu::Char16Ptr*);
    using MutableDestroy = void (APS5_VABI*)(Icu::Char16Ptr*);
    for (const Mutable construct : {&_ZN6icu_689Char16PtrC1EPDs_nid_postfix, &_ZN6icu_689Char16PtrC2EPDs_nid_postfix}) {
        Icu::Char16Ptr value{nullptr};
        construct(&value, text + 1);
        Expect(value.pointer == text + 1, "Char16Ptr(char16_t*)");
        ExpectInvalid([&] { construct(nullptr, text); }, "Char16Ptr(char16_t*) on null object");
    }
    for (const MutableUnits construct : {&_ZN6icu_689Char16PtrC1EPt_nid_postfix, &_ZN6icu_689Char16PtrC2EPt_nid_postfix}) {
        Icu::Char16Ptr value{nullptr};
        construct(&value, units);
        Expect(value.pointer == text, "Char16Ptr(uint16_t*)");
        ExpectInvalid([&] { construct(nullptr, units); }, "Char16Ptr(uint16_t*) on null object");
    }
    for (const MutableNull construct : {&_ZN6icu_689Char16PtrC1EDn_nid_postfix, &_ZN6icu_689Char16PtrC2EDn_nid_postfix}) {
        Icu::Char16Ptr value{text};
        construct(&value, nullptr);
        Expect(value.pointer == nullptr, "Char16Ptr(nullptr_t)");
        ExpectInvalid([&] { construct(nullptr, nullptr); }, "Char16Ptr(nullptr_t) on null object");
    }
    for (const MutableGet get : {&_ZNK6icu_689Char16Ptr3getEv_nid_postfix, &_ZNK6icu_689Char16PtrcvPDsEv_nid_postfix}) {
        const Icu::Char16Ptr value{text};
        Expect(get(&value) == text, "Char16Ptr get");
        const Icu::Char16Ptr empty{nullptr};
        Expect(get(&empty) == nullptr, "Char16Ptr get null");
        ExpectInvalid([&] { get(nullptr); }, "Char16Ptr get on null object");
    }
    for (const MutableDestroy destroy : {&_ZN6icu_689Char16PtrD1Ev_nid_postfix, &_ZN6icu_689Char16PtrD2Ev_nid_postfix}) {
        Icu::Char16Ptr value{text};
        destroy(&value);
        Expect(value.pointer == text, "~Char16Ptr");
    }

    const char16_t* constant = text;
    const auto* constantUnits = reinterpret_cast<const std::uint16_t*>(text + 1);
    using Const = void (APS5_VABI*)(Icu::ConstChar16Ptr*, const char16_t*);
    using ConstUnits = void (APS5_VABI*)(Icu::ConstChar16Ptr*, const std::uint16_t*);
    using ConstNull = void (APS5_VABI*)(Icu::ConstChar16Ptr*, std::nullptr_t);
    using ConstGet = const char16_t* (APS5_VABI*)(const Icu::ConstChar16Ptr*);
    using ConstDestroy = void (APS5_VABI*)(Icu::ConstChar16Ptr*);
    for (const Const construct : {&_ZN6icu_6814ConstChar16PtrC1EPKDs_nid_postfix, &_ZN6icu_6814ConstChar16PtrC2EPKDs_nid_postfix}) {
        Icu::ConstChar16Ptr value{nullptr};
        construct(&value, constant);
        Expect(value.pointer == text, "ConstChar16Ptr(const char16_t*)");
        ExpectInvalid([&] { construct(nullptr, constant); }, "ConstChar16Ptr(const char16_t*) on null object");
    }
    for (const ConstUnits construct : {&_ZN6icu_6814ConstChar16PtrC1EPKt_nid_postfix, &_ZN6icu_6814ConstChar16PtrC2EPKt_nid_postfix}) {
        Icu::ConstChar16Ptr value{nullptr};
        construct(&value, constantUnits);
        Expect(value.pointer == text + 1, "ConstChar16Ptr(const uint16_t*)");
        ExpectInvalid([&] { construct(nullptr, constantUnits); }, "ConstChar16Ptr(const uint16_t*) on null object");
    }
    for (const ConstNull construct : {&_ZN6icu_6814ConstChar16PtrC1EDn_nid_postfix, &_ZN6icu_6814ConstChar16PtrC2EDn_nid_postfix}) {
        Icu::ConstChar16Ptr value{text};
        construct(&value, nullptr);
        Expect(value.pointer == nullptr, "ConstChar16Ptr(nullptr_t)");
        ExpectInvalid([&] { construct(nullptr, nullptr); }, "ConstChar16Ptr(nullptr_t) on null object");
    }
    for (const ConstGet get : {&_ZNK6icu_6814ConstChar16Ptr3getEv_nid_postfix, &_ZNK6icu_6814ConstChar16PtrcvPKDsEv_nid_postfix}) {
        const Icu::ConstChar16Ptr value{text + 2};
        Expect(get(&value) == text + 2, "ConstChar16Ptr get");
        const Icu::ConstChar16Ptr empty{nullptr};
        Expect(get(&empty) == nullptr, "ConstChar16Ptr get null");
        ExpectInvalid([&] { get(nullptr); }, "ConstChar16Ptr get on null object");
    }
    for (const ConstDestroy destroy : {&_ZN6icu_6814ConstChar16PtrD1Ev_nid_postfix, &_ZN6icu_6814ConstChar16PtrD2Ev_nid_postfix}) {
        Icu::ConstChar16Ptr value{text};
        destroy(&value);
        Expect(value.pointer == text, "~ConstChar16Ptr");
    }
}

void Pieces() {
    static const char text[16] = "abcdef";
    constexpr auto max = std::numeric_limits<std::int32_t>::max();
    constexpr auto min = std::numeric_limits<std::int32_t>::min();

    using Default = void (APS5_VABI*)(Icu::StringPiece*);
    for (const Default construct : {&_ZN6icu_6811StringPieceC1Ev_nid_postfix, &_ZN6icu_6811StringPieceC2Ev_nid_postfix,
                                    &_ZN6icu_6811StringPiece5clearEv_nid_postfix}) {
        Icu::StringPiece value;
        Fill(value);
        construct(&value);
        Expect(Same(value, nullptr, 0), "StringPiece() / clear");
        ExpectInvalid([&] { construct(nullptr); }, "StringPiece() / clear on null object");
    }
    using Null = void (APS5_VABI*)(Icu::StringPiece*, std::nullptr_t);
    for (const Null construct : {&_ZN6icu_6811StringPieceC1EDn_nid_postfix, &_ZN6icu_6811StringPieceC2EDn_nid_postfix}) {
        Icu::StringPiece value;
        Fill(value);
        construct(&value, nullptr);
        Expect(Same(value, nullptr, 0), "StringPiece(nullptr_t)");
        ExpectInvalid([&] { construct(nullptr, nullptr); }, "StringPiece(nullptr_t) on null object");
    }
    using Pair = void (APS5_VABI*)(Icu::StringPiece*, const char*, std::int32_t);
    for (const Pair construct : {&_ZN6icu_6811StringPieceC1EPKci_nid_postfix, &_ZN6icu_6811StringPieceC2EPKci_nid_postfix,
                                 &_ZN6icu_6811StringPiece3setEPKci_nid_postfix}) {
        for (const std::int32_t length : {0, 3, -1, max, min}) {
            Icu::StringPiece value;
            Fill(value);
            construct(&value, text + 1, length);
            Expect(Same(value, text + 1, length), "StringPiece(const char*, int32_t) / set");
        }
        Icu::StringPiece value;
        Fill(value);
        construct(&value, nullptr, 5);
        Expect(Same(value, nullptr, 5), "StringPiece(nullptr data, 5) / set");
        ExpectInvalid([&] { construct(nullptr, text, 1); }, "StringPiece(const char*, int32_t) / set on null object");
    }

    const Icu::StringPiece piece{text + 2, 3};
    Expect(_ZNK6icu_6811StringPiece4dataEv_nid_postfix(&piece) == text + 2, "data");
    Expect(_ZNK6icu_6811StringPiece6lengthEv_nid_postfix(&piece) == 3, "length");
    Expect(_ZNK6icu_6811StringPiece4sizeEv_nid_postfix(&piece) == 3, "size");
    const Icu::StringPiece negative{text, -4};
    Expect(_ZNK6icu_6811StringPiece6lengthEv_nid_postfix(&negative) == -4, "negative length");
    Expect(_ZNK6icu_6811StringPiece4sizeEv_nid_postfix(&negative) == -4, "negative size");
    ExpectInvalid([] { _ZNK6icu_6811StringPiece4dataEv_nid_postfix(nullptr); }, "data on null object");
    ExpectInvalid([] { _ZNK6icu_6811StringPiece6lengthEv_nid_postfix(nullptr); }, "length on null object");
    ExpectInvalid([] { _ZNK6icu_6811StringPiece4sizeEv_nid_postfix(nullptr); }, "size on null object");

    struct Prefix {
        std::int32_t length;
        std::int32_t count;
        std::int32_t offset;
        std::int32_t remaining;
    };
    for (const auto& c : {Prefix{6, 0, 0, 6}, Prefix{6, 2, 2, 4}, Prefix{6, 6, 6, 0}, Prefix{6, 7, 6, 0}, Prefix{6, max, 6, 0},
                          Prefix{6, -1, 0, 6}, Prefix{6, min, 0, 6}, Prefix{0, 3, 0, 0}, Prefix{-2, 1, -2, 0}, Prefix{-2, 0, -2, 0},
                          Prefix{-2, -1, 0, -2}}) {
        Icu::StringPiece value;
        Fill(value);
        value.data = text + 3;
        value.length = c.length;
        _ZN6icu_6811StringPiece13remove_prefixEi_nid_postfix(&value, c.count);
        Expect(Same(value, text + 3 + c.offset, c.remaining), "remove_prefix");
    }
    _ZN6icu_6811StringPiece13remove_prefixEi_nid_postfix(nullptr, -1);
    ExpectInvalid([] { _ZN6icu_6811StringPiece13remove_prefixEi_nid_postfix(nullptr, 0); }, "remove_prefix on null object");

    const auto substr = &_ZNK6icu_6811StringPiece6substrEii_nid_postfix;
    const Icu::StringPiece whole{text, 6};
    Expect(Same(substr, whole, 0, max, text, 6), "substr(0, npos)");
    Expect(Same(substr, whole, 2, 3, text + 2, 3), "substr(2, 3)");
    Expect(Same(substr, whole, 2, 10, text + 2, 4), "substr(2, 10)");
    Expect(Same(substr, whole, -5, 2, text, 2), "substr(-5, 2)");
    Expect(Same(substr, whole, min, max, text, 6), "substr(min, npos)");
    Expect(Same(substr, whole, 6, 1, text + 6, 0), "substr(6, 1)");
    Expect(Same(substr, whole, 9, 1, text + 6, 0), "substr(9, 1)");
    Expect(Same(substr, whole, max, max, text + 6, 0), "substr(npos, npos)");
    Expect(Same(substr, whole, 1, -1, text + 1, 0), "substr(1, -1)");
    Expect(Same(substr, whole, 1, min, text + 1, 0), "substr(1, min)");
    Expect(Same(substr, whole, 1, 0, text + 1, 0), "substr(1, 0)");
    const Icu::StringPiece backwards{text + 4, -3};
    Expect(Same(substr, backwards, 1, 2, text + 1, 0), "substr on negative length");
    Expect(Same(substr, backwards, -1, 2, text + 4, -3), "substr(-1, 2) on negative length");
    Expect(Same(substr, backwards, -1, -1, text + 4, 0), "substr(-1, -1) on negative length");
    const Icu::StringPiece empty{nullptr, 0};
    Expect(Same(substr, empty, 0, max, nullptr, 0), "substr on empty");
    ExpectInvalid([&] { substr(nullptr, 0, 1); }, "substr on null object");
}

}

int main() {
    errno = EDOM;
    Char16Pointers();
    Pieces();
    return EXIT_SUCCESS;
}
