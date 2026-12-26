#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using IcuRecoveredTest::Require;

using Convert = std::int32_t (APS5_VABI*)(const UIDNA*, const char16_t*, std::int32_t, char16_t*, std::int32_t,
                                          UIDNAInfo*, std::int32_t*);

static_assert(std::is_same_v<decltype(&uidna_close_nid_postfix), void (APS5_VABI*)(UIDNA*)>);
static_assert(std::is_same_v<decltype(&uidna_nameToASCII_nid_postfix), Convert>);
static_assert(std::is_same_v<decltype(&uidna_nameToUnicode_nid_postfix), Convert>);
static_assert(std::is_same_v<decltype(&uidna_openUTS46_nid_postfix), UIDNA* (APS5_VABI*)(std::uint32_t, std::int32_t*)>);

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t InputTooLong = 31;
constexpr std::int32_t NotTerminated = -124;

constexpr std::uint32_t UseStd3Rules = 2;
constexpr std::uint32_t CheckBidi = 4;
constexpr std::uint32_t CheckContextJ = 8;
constexpr std::uint32_t NontransitionalToAscii = 0x10;
constexpr std::uint32_t NontransitionalToUnicode = 0x20;
constexpr std::uint32_t CheckContextO = 0x40;
constexpr std::uint32_t WebKitOptions = CheckBidi | CheckContextJ | NontransitionalToAscii | NontransitionalToUnicode;

constexpr std::uint32_t EmptyLabel = 1;
constexpr std::uint32_t LabelTooLong = 2;
constexpr std::uint32_t DomainNameTooLong = 4;
constexpr std::uint32_t LeadingHyphen = 8;
constexpr std::uint32_t TrailingHyphen = 0x10;
constexpr std::uint32_t Hyphen34 = 0x20;
constexpr std::uint32_t LeadingCombiningMark = 0x40;
constexpr std::uint32_t Disallowed = 0x80;
constexpr std::uint32_t Punycode = 0x100;
constexpr std::uint32_t InvalidAceLabel = 0x400;
constexpr std::uint32_t Bidi = 0x800;
constexpr std::uint32_t ContextJ = 0x1000;
constexpr std::uint32_t ContextOPunctuation = 0x2000;
constexpr std::uint32_t ContextODigits = 0x4000;

struct Info {
    std::int16_t size = 16;
    std::int8_t isTransitionalDifferent = 0x55;
    std::int8_t reservedB3 = 0x55;
    std::uint32_t errors = 0x55555555;
    std::int32_t reservedI2 = 0x55555555;
    std::int32_t reservedI3 = 0x55555555;
};
static_assert(sizeof(Info) == 16);

UIDNAInfo* Guest(Info& info) {
    return reinterpret_cast<UIDNAInfo*>(&info);
}

template<typename TAction>
void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try {
        action();
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted, location);
}

class Handle {
public:
    explicit Handle(std::uint32_t options) {
        std::int32_t status = 0;
        value = uidna_openUTS46_nid_postfix(options, &status);
        Require(value != nullptr && status == 0);
    }
    ~Handle() { uidna_close_nid_postfix(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    const UIDNA* Get() const { return value; }

private:
    UIDNA* value = nullptr;
};

void Check(Convert convert, std::uint32_t options, std::u16string_view input, std::u16string_view expected,
           std::uint32_t errors = 0, bool transitionalDifferent = false,
           std::source_location location = std::source_location::current()) {
    const Handle idna(options);
    std::u16string name(input);
    for (const bool terminated : {false, true}) {
        if (terminated && name.find(u'\0') != std::u16string::npos) continue;
        std::vector<char16_t> dest(expected.size() + 8, 0xa5a5);
        Info info;
        std::int32_t status = 0;
        const auto length = convert(idna.Get(), name.data(), terminated ? -1 : static_cast<std::int32_t>(name.size()),
                                    dest.data(), static_cast<std::int32_t>(dest.size()), Guest(info), &status);
        Require(status == 0, location);
        Require(length == static_cast<std::int32_t>(expected.size()), location);
        Require(std::u16string_view(dest.data(), expected.size()) == expected, location);
        Require(dest[expected.size()] == 0, location);
        Require(info.size == 16 && info.reservedB3 == 0 && info.reservedI2 == 0 && info.reservedI3 == 0, location);
        Require(info.errors == errors, location);
        Require(info.isTransitionalDifferent == (transitionalDifferent ? 1 : 0), location);
    }
}

void CheckOpenAndClose() {
    for (const auto incoming : {1, 2, 7, 15, 16, 27, 0x7fffffff}) {
        for (const auto options : {0u, 0xffffffffu}) {
            std::int32_t status = incoming;
            Require(uidna_openUTS46_nid_postfix(options, &status) == nullptr);
            Require(status == incoming);
        }
    }
    for (const auto incoming : {0, -128, -124, -1}) {
        for (const auto options : {0u, WebKitOptions, 0xffffffffu}) {
            std::int32_t status = incoming;
            UIDNA* first = uidna_openUTS46_nid_postfix(options, &status);
            UIDNA* second = uidna_openUTS46_nid_postfix(options, &status);
            Require(first && second && first != second);
            Require(status == incoming);
            uidna_close_nid_postfix(first);
            RequireFault([&] { uidna_close_nid_postfix(first); });
            uidna_close_nid_postfix(second);
        }
    }
    RequireFault([] { uidna_openUTS46_nid_postfix(0, nullptr); });

    const auto before = NotImplementedCalls_nid_no_patch();
    uidna_close_nid_postfix(nullptr);
    Require(NotImplementedCalls_nid_no_patch() == before);

    auto storage = IcuRecoveredTest::Filler();
    RequireFault([&] { uidna_close_nid_postfix(reinterpret_cast<UIDNA*>(storage.data())); });
    RequireFault([] { uidna_close_nid_postfix(reinterpret_cast<UIDNA*>(std::uintptr_t{1})); });
    Require(IcuRecoveredTest::Unchanged(storage));
}

void CheckArguments(Convert convert) {
    const Handle opened(WebKitOptions);
    const UIDNA* idna = opened.Get();
    std::array<char16_t, 4> name{u'a', u'b', u'c', 0};
    std::array<char16_t, 4> dest{u'x', u'y', u'z', 0};
    const auto probeName = name;
    const auto probeDest = dest;
    Info info;
    const Info probe = info;
    const auto unchanged = [&] {
        return name == probeName && dest == probeDest && std::memcmp(&info, &probe, sizeof(info)) == 0;
    };

    for (const auto incoming : {1, 2, 7, 15, 16, 27, 0x7fffffff}) {
        std::int32_t status = incoming;
        Require(convert(idna, nullptr, 5, dest.data(), -1, nullptr, &status) == 0);
        Require(status == incoming && unchanged());
    }

    for (const auto incoming : {0, -128, -124, -1}) {
        std::int32_t status = incoming;
        const auto rejected = [&](const char16_t* source, std::int32_t length, char16_t* target, std::int32_t capacity,
                                  UIDNAInfo* target2) {
            status = incoming;
            const auto result = convert(idna, source, length, target, capacity, target2, &status);
            return result == 0 && status == IllegalArgument && unchanged();
        };
        Require(rejected(name.data(), 3, dest.data(), 4, nullptr));
        for (const std::int16_t size : {15, 0, -1, -32768}) {
            Info small;
            small.size = size;
            const Info before = small;
            Require(rejected(name.data(), 3, dest.data(), 4, Guest(small)));
            Require(std::memcmp(&small, &before, sizeof(small)) == 0);
        }
        Require(rejected(nullptr, 3, dest.data(), 4, Guest(info)));
        Require(rejected(nullptr, -1, dest.data(), 4, Guest(info)));
        Require(rejected(name.data(), -2, dest.data(), 4, Guest(info)));
        Require(rejected(name.data(), 3, nullptr, 4, Guest(info)));
        Require(rejected(name.data(), 3, dest.data(), -1, Guest(info)));
        Require(rejected(name.data(), 3, name.data(), 4, Guest(info)));
    }

    std::int32_t status = 0;
    RequireFault([&] { convert(idna, name.data(), 3, dest.data(), 4, Guest(info), nullptr); });
    Require(unchanged());
    RequireFault([&] { convert(nullptr, name.data(), 3, dest.data(), 4, Guest(info), &status); });
    Require(status == 0 && name == probeName && dest == probeDest);
    auto storage = IcuRecoveredTest::Filler();
    RequireFault([&] {
        convert(reinterpret_cast<const UIDNA*>(storage.data()), name.data(), 3, dest.data(), 4, Guest(info), &status);
    });
    Require(status == 0 && dest == probeDest);

    auto* unmapped = reinterpret_cast<char16_t*>(std::uintptr_t{0x10});
    RequireFault([&] { convert(idna, unmapped, 3, dest.data(), 4, Guest(info), &status); });
    RequireFault([&] { convert(idna, unmapped, -1, dest.data(), 4, Guest(info), &status); });
    RequireFault([&] { convert(idna, name.data(), 3, unmapped, 4, Guest(info), &status); });
    RequireFault([&] { convert(idna, name.data(), 3, dest.data(), 4, reinterpret_cast<UIDNAInfo*>(unmapped), &status); });
    Require(status == 0 && dest == probeDest);
}

void CheckInfoSize(Convert convert) {
    const Handle idna(WebKitOptions);
    std::array<std::uint8_t, 48> bytes;
    bytes.fill(0xa5);
    const std::int16_t size = 40;
    std::memcpy(bytes.data(), &size, sizeof(size));
    std::array<char16_t, 8> dest{};
    std::int32_t status = 0;
    Require(convert(idna.Get(), u"-a", 2, dest.data(), 8, reinterpret_cast<UIDNAInfo*>(bytes.data()), &status) == 2);
    Info head;
    std::memcpy(&head, bytes.data(), sizeof(head));
    Require(status == 0 && head.size == 40 && head.isTransitionalDifferent == 0 && head.errors == LeadingHyphen);
    Require(std::all_of(bytes.begin() + 8, bytes.begin() + 40, [](std::uint8_t byte) { return byte == 0; }));
    Require(std::all_of(bytes.begin() + 40, bytes.end(), [](std::uint8_t byte) { return byte == 0xa5; }));
}

void CheckCapacity(Convert convert, std::u16string_view input, std::u16string_view expected) {
    const Handle idna(WebKitOptions);
    const auto length = static_cast<std::int32_t>(expected.size());
    for (const auto incoming : {0, -128, NotTerminated}) {
        for (std::int32_t capacity = 0; capacity <= length + 2; ++capacity) {
            std::vector<char16_t> dest(expected.size() + 8, 0xa5a5);
            Info info;
            std::int32_t status = incoming;
            Require(convert(idna.Get(), input.data(), static_cast<std::int32_t>(input.size()), dest.data(), capacity,
                            Guest(info), &status) == length);
            Require(info.errors == 0);
            std::size_t written = 0;
            if (capacity < length) {
                Require(status == BufferOverflow);
            } else {
                Require(std::u16string_view(dest.data(), expected.size()) == expected);
                written = expected.size();
                if (capacity == length) {
                    Require(status == NotTerminated);
                } else {
                    Require(status == (incoming == NotTerminated ? 0 : incoming));
                    Require(dest[written++] == 0);
                }
            }
            Require(std::all_of(dest.begin() + static_cast<std::ptrdiff_t>(written), dest.end(),
                                [](char16_t unit) { return unit == 0xa5a5; }));
        }
        Info info;
        std::int32_t status = incoming;
        Require(convert(idna.Get(), input.data(), static_cast<std::int32_t>(input.size()), nullptr, 0, Guest(info),
                        &status) == length);
        Require(status == BufferOverflow);
    }

    std::vector<char16_t> dest(expected.size() + 1, 0xa5a5);
    Info info;
    std::int32_t status = 0;
    Require(convert(idna.Get(), input.data(), static_cast<std::int32_t>(input.size()), dest.data(), INT32_MAX,
                    Guest(info), &status) == length);
    Require(status == 0 && std::u16string_view(dest.data(), expected.size()) == expected && dest[expected.size()] == 0);
}

void CheckEmptyName(Convert convert) {
    const Handle idna(WebKitOptions);
    Info info;
    std::int32_t status = 0;
    Require(convert(idna.Get(), nullptr, 0, nullptr, 0, Guest(info), &status) == 0);
    Require(status == NotTerminated && info.errors == EmptyLabel);
    Check(convert, WebKitOptions, u"", u"", EmptyLabel);
}

void CheckAscii() {
    for (const Convert convert : {&uidna_nameToASCII_nid_postfix, &uidna_nameToUnicode_nid_postfix}) {
        Check(convert, WebKitOptions, u"example.com", u"example.com");
        Check(convert, WebKitOptions, u"WWW.eXample.cOm", u"www.example.com");
        Check(convert, WebKitOptions, u"example.com.", u"example.com.");
        Check(convert, WebKitOptions, u"a..b", u"a..b", EmptyLabel);
        Check(convert, WebKitOptions, u"-a.b-", u"-a.b-", LeadingHyphen | TrailingHyphen);
        Check(convert, WebKitOptions, u"ab--c", u"ab--c", Hyphen34);
        Check(convert, WebKitOptions, u"a_b.c", u"a_b.c");
        Check(convert, WebKitOptions, std::u16string_view(u"a\0b", 3), std::u16string_view(u"a\0b", 3));
        Check(convert, WebKitOptions | UseStd3Rules, u"a_b.c", u"a\uFFFDb.c", Disallowed);
    }
}

void CheckNonAscii() {
    const Convert ascii = &uidna_nameToASCII_nid_postfix;
    const Convert unicode = &uidna_nameToUnicode_nid_postfix;

    Check(ascii, WebKitOptions, u"M\u00FCnchen.de", u"xn--mnchen-3ya.de");
    Check(ascii, WebKitOptions, u"mu\u0308nchen.de", u"xn--mnchen-3ya.de");
    Check(unicode, WebKitOptions, u"xn--mnchen-3ya.de", u"m\u00FCnchen.de");
    Check(unicode, WebKitOptions, u"XN--MNCHEN-3YA.DE", u"m\u00FCnchen.de");
    Check(ascii, WebKitOptions, u"\u043F\u0440\u0438\u043C\u0435\u0440.\u0438\u0441\u043F\u044B\u0442\u0430\u043D\u0438\u0435",
          u"xn--e1afmkfd.xn--80akhbyknj4f");
    Check(ascii, WebKitOptions, u"\u4F8B\u3048\u3002\u30C6\u30B9\u30C8", u"xn--r8jz45g.xn--zckzah");
    Check(unicode, WebKitOptions, u"xn--r8jz45g.xn--zckzah", u"\u4F8B\u3048.\u30C6\u30B9\u30C8");
    Check(ascii, WebKitOptions, u"\uFF21\uFF22\uFF23", u"abc");
    Check(ascii, WebKitOptions, u"\U0001F4A9.la", u"xn--ls8h.la");
    Check(unicode, WebKitOptions, u"xn--ls8h.la", u"\U0001F4A9.la");
    Check(ascii, WebKitOptions, u"a\u00ADb", u"ab");
}

void CheckTransitional() {
    const Convert ascii = &uidna_nameToASCII_nid_postfix;
    const Convert unicode = &uidna_nameToUnicode_nid_postfix;

    Check(ascii, NontransitionalToAscii, u"fa\u00DF.de", u"xn--fa-hia.de", 0, true);
    Check(ascii, 0, u"fa\u00DF.de", u"fass.de", 0, true);
    Check(ascii, NontransitionalToUnicode, u"fa\u00DF.de", u"fass.de", 0, true);
    Check(unicode, NontransitionalToUnicode, u"fa\u00DF.de", u"fa\u00DF.de", 0, true);
    Check(unicode, 0, u"fa\u00DF.de", u"fass.de", 0, true);
    Check(unicode, NontransitionalToAscii, u"fa\u00DF.de", u"fass.de", 0, true);
    Check(unicode, 0, u"xn--fa-hia.de", u"fa\u00DF.de");
}

void CheckErrors() {
    const Convert ascii = &uidna_nameToASCII_nid_postfix;
    const Convert unicode = &uidna_nameToUnicode_nid_postfix;

    Check(unicode, WebKitOptions, u"a\u2FF0b", u"a\uFFFDb", Disallowed);
    Check(unicode, WebKitOptions, u"a\xD800", u"a\uFFFD", Disallowed);
    Check(unicode, WebKitOptions, u"\u0308a", u"\uFFFDa", LeadingCombiningMark);
    Check(unicode, WebKitOptions, u"xn--a-\u00E4", u"xn--a-\u00E4", Punycode);
    Check(ascii, WebKitOptions, u"xn--", u"xn--\uFFFD", InvalidAceLabel);
    Check(ascii, WebKitOptions, u"xn--abc-", u"xn--abc-\uFFFD", InvalidAceLabel);
    Check(unicode, CheckContextJ | NontransitionalToUnicode, u"a\u200Cb", u"a\u200Cb", ContextJ, true);
    Check(unicode, NontransitionalToUnicode, u"a\u200Cb", u"a\u200Cb", 0, true);
    Check(unicode, WebKitOptions, u"\u0915\u094D\u200D\u0937", u"\u0915\u094D\u200D\u0937", 0, true);
    Check(unicode, WebKitOptions, u"\u05D0a", u"\u05D0a", Bidi);
    Check(unicode, NontransitionalToUnicode, u"\u05D0a", u"\u05D0a");
    Check(unicode, CheckContextO, u"a\u00B7b", u"a\u00B7b", ContextOPunctuation);
    Check(unicode, CheckContextO, u"l\u00B7l", u"l\u00B7l");
    Check(unicode, CheckContextO, u"\u0660\u06F0", u"\u0660\u06F0", ContextODigits);
    Check(unicode, 0, u"a\u00B7b", u"a\u00B7b");

    const std::u16string longLabel(64, u'a');
    Check(ascii, WebKitOptions, longLabel, longLabel, LabelTooLong);
    Check(unicode, WebKitOptions, longLabel, longLabel);
    const std::u16string label(63, u'a');
    const std::u16string longest = label + u"." + label + u"." + label + u"." + std::u16string(61, u'a');
    Check(ascii, WebKitOptions, longest, longest);
    Check(ascii, WebKitOptions, longest + u".", longest + u".");
    Check(ascii, WebKitOptions, longest + u"a", longest + u"a", DomainNameTooLong);
    Check(unicode, WebKitOptions, longest + u"a", longest + u"a");
}

void CheckLongName() {
    std::u16string name;
    std::u16string expected;
    for (int index = 0; index < 3000; ++index) {
        name += u"M\u00DCNCHEN.";
        expected += u"m\u00FCnchen.";
    }
    Check(&uidna_nameToUnicode_nid_postfix, WebKitOptions, name, expected);
}

void CheckTooLongLabel() {
    const Handle idna(WebKitOptions);
    const std::u16string name(1001, u'\u00FC');
    std::vector<char16_t> dest(8192, 0xa5a5);
    Info info;
    std::int32_t status = 0;
    const auto length = uidna_nameToASCII_nid_postfix(idna.Get(), name.data(), static_cast<std::int32_t>(name.size()),
                                                      dest.data(), static_cast<std::int32_t>(dest.size()), Guest(info),
                                                      &status);
    Require(status == InputTooLong);
    Require(length == static_cast<std::int32_t>(name.size()));
    Require(info.size == 16 && info.isTransitionalDifferent == 0 && info.reservedB3 == 0 && info.errors == 0);
    Require(info.reservedI2 == 0 && info.reservedI3 == 0);
    Require(std::all_of(dest.begin(), dest.end(), [](char16_t unit) { return unit == 0xa5a5; }));
}

void CheckBundledVersionDifferences() {
    Check(&uidna_nameToUnicode_nid_postfix, UseStd3Rules, u"a\u2260b", u"a\u2260b");
    Check(&uidna_nameToUnicode_nid_postfix, WebKitOptions, u"xn--xn---epa", u"xn--xn---epa\uFFFD", InvalidAceLabel);
}

void CheckSharedHandle() {
    const Handle idna(WebKitOptions);
    std::atomic<bool> ok{true};
    std::vector<std::thread> threads;
    for (int index = 0; index < 4; ++index) {
        threads.emplace_back([&] {
            for (int turn = 0; turn < 200; ++turn) {
                std::array<char16_t, 32> dest{};
                Info info;
                std::int32_t status = 0;
                const auto length = uidna_nameToASCII_nid_postfix(idna.Get(), u"m\u00FCnchen.de", -1, dest.data(), 32,
                                                                  Guest(info), &status);
                if (length != 17 || status != 0 || info.errors != 0 ||
                    std::u16string_view(dest.data(), 17) != u"xn--mnchen-3ya.de") {
                    ok = false;
                }
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(ok);
}

} // namespace

void CheckIcuIdna() {
    CheckOpenAndClose();
    for (const Convert convert : {&uidna_nameToASCII_nid_postfix, &uidna_nameToUnicode_nid_postfix}) {
        CheckArguments(convert);
        CheckInfoSize(convert);
        CheckEmptyName(convert);
    }
    CheckCapacity(&uidna_nameToASCII_nid_postfix, u"m\u00FCnchen.de", u"xn--mnchen-3ya.de");
    CheckCapacity(&uidna_nameToUnicode_nid_postfix, u"xn--mnchen-3ya.de", u"m\u00FCnchen.de");
    CheckAscii();
    CheckNonAscii();
    CheckTransitional();
    CheckErrors();
    CheckLongName();
    CheckTooLongLabel();
    CheckBundledVersionDifferences();
    CheckSharedHandle();
}
