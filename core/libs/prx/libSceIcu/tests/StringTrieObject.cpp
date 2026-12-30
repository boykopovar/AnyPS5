#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/StringTrieObject.hpp"
#include "unicode/appendable.h"
#include "unicode/bytestream.h"
#include "unicode/bytestrie.h"
#include "unicode/bytestriebuilder.h"
#include "unicode/ucharstrie.h"
#include "unicode/ucharstriebuilder.h"
#include "unicode/unistr.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU string trie check failed at line %u\n", location.line());
    std::abort();
}

struct GuestSink {
    const void* const* methods;
    std::string text;
};

void APS5_VABI AppendBytes(GuestSink* sink, const char* bytes, std::int32_t length) {
    sink->text.append(bytes, static_cast<std::size_t>(length));
}

struct GuestOutput {
    const void* const* methods;
    std::u16string text;
    std::int32_t reserved = 0;
};

std::int8_t APS5_VABI AppendUnit(GuestOutput* output, char16_t unit) {
    output->text.push_back(unit);
    return 1;
}

std::int8_t APS5_VABI Reserve(GuestOutput* output, std::int32_t units) {
    output->reserved = units;
    return 1;
}

class HostOutput : public icu::Appendable {
public:
    UBool appendCodeUnit(char16_t unit) override {
        text.push_back(unit);
        return true;
    }
    UBool reserveAppendCapacity(std::int32_t units) override {
        reserved = units;
        return true;
    }
    std::u16string text;
    std::int32_t reserved = 0;
};

const std::array<const void*, 5> SinkMethods{nullptr, nullptr, reinterpret_cast<const void*>(&AppendBytes), nullptr, nullptr};
const std::array<const void*, 8> OutputMethods{nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&AppendUnit), nullptr, nullptr, reinterpret_cast<const void*>(&Reserve), nullptr};

struct BytesApi {
    using Unit = std::uint8_t;
    using Text = std::string;
    using Host = icu::BytesTrie;
    using Object = Icu::BytesTrieObject;
    static constexpr std::int32_t MinLinearMatch = 0x10;

    static std::vector<Unit> Build(const std::map<Text, std::int32_t>& entries, UStringTrieBuildOption option) {
        UErrorCode status = U_ZERO_ERROR;
        icu::BytesTrieBuilder builder(status);
        for (const auto& [text, value] : entries) builder.add(icu::StringPiece(text.data(), static_cast<std::int32_t>(text.size())), value, status);
        const auto bytes = builder.buildStringPiece(option, status);
        Require(U_SUCCESS(status));
        return {reinterpret_cast<const Unit*>(bytes.data()), reinterpret_cast<const Unit*>(bytes.data()) + bytes.length()};
    }

    static void Construct(Object* self, const Unit* units) { _ZN6icu_689BytesTrieC1EPKv_nid_postfix(self, units); }
    static void Copy(Object* self, const Object* other) { _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(self, other); }
    static std::int32_t Current(const Object* self) { return _ZNK6icu_689BytesTrie7currentEv_nid_postfix(self); }
    static std::int32_t First(Object* self, std::int32_t unit) { return _ZN6icu_689BytesTrie5firstEi_nid_postfix(self, unit); }
    static std::int32_t Next(Object* self, std::int32_t unit) { return _ZN6icu_689BytesTrie4nextEi_nid_postfix(self, unit); }
    static std::int32_t NextText(Object* self, const Text& text, std::int32_t length) { return _ZN6icu_689BytesTrie4nextEPKci_nid_postfix(self, text.c_str(), length); }
    static std::int32_t HostNextText(Host& host, const Text& text, std::int32_t length) { return host.next(text.c_str(), length); }
    static std::int32_t NextNode(Object* self, const Unit* units, std::int32_t unit) { return _ZN6icu_689BytesTrie8nextImplEPKhi_nid_postfix(self, units, unit); }
    static std::int32_t Branch(Object* self, const Unit* units, std::int32_t length, std::int32_t unit) { return _ZN6icu_689BytesTrie10branchNextEPKhii_nid_postfix(self, units, length, unit); }
    static bool Unique(const Unit* units, std::int32_t* value, bool have = false) { return _ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(units, have ? 1 : 0, value) != 0; }
    static const Unit* UniqueInBranch(const Unit* units, std::int32_t length, std::int32_t* value) { return _ZN6icu_689BytesTrie25findUniqueValueFromBranchEPKhiaRi_nid_postfix(units, length, 0, value); }
    static std::int32_t Value(const Unit* position) { return _ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(position + 1, *position >> 1); }
    static Object* Restore(Object* self, std::uint64_t state) { return _ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(self, state); }

    static std::string HostUnits(const Host& host) {
        std::string units;
        icu::StringByteSink<std::string> sink(&units);
        static_cast<void>(host.getNextBytes(sink));
        return units;
    }

    static void CompareNextUnits(const Host& host, const Object* self) {
        std::string expected;
        icu::StringByteSink<std::string> hostSink(&expected);
        GuestSink sink{SinkMethods.data(), {}};
        Require(host.getNextBytes(hostSink) == _ZNK6icu_689BytesTrie12getNextBytesERNS_8ByteSinkE_nid_postfix(self, reinterpret_cast<Icu::LocaleByteSink*>(&sink)));
        Require(sink.text == expected);
    }

    static std::string BranchUnits(const Unit* units, std::int32_t length) {
        GuestSink sink{SinkMethods.data(), {}};
        _ZN6icu_689BytesTrie18getNextBranchBytesEPKhiRNS_8ByteSinkE_nid_postfix(units, length, reinterpret_cast<Icu::LocaleByteSink*>(&sink));
        return sink.text;
    }
};

struct UCharsApi {
    using Unit = char16_t;
    using Text = std::u16string;
    using Host = icu::UCharsTrie;
    using Object = Icu::UCharsTrieObject;
    static constexpr std::int32_t MinLinearMatch = 0x30;

    static std::vector<Unit> Build(const std::map<Text, std::int32_t>& entries, UStringTrieBuildOption option) {
        UErrorCode status = U_ZERO_ERROR;
        icu::UCharsTrieBuilder builder(status);
        for (const auto& [text, value] : entries) builder.add(icu::UnicodeString(text.data(), static_cast<std::int32_t>(text.size())), value, status);
        icu::UnicodeString units;
        builder.buildUnicodeString(option, units, status);
        Require(U_SUCCESS(status));
        return {units.getBuffer(), units.getBuffer() + units.length()};
    }

    static void Construct(Object* self, const Unit* units) {
        const Object source{nullptr, units, units, -1};
        _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(self, &source);
    }
    static void Copy(Object* self, const Object* other) { _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(self, other); }
    static std::int32_t Current(const Object* self) { return _ZNK6icu_6810UCharsTrie7currentEv_nid_postfix(self); }
    static std::int32_t First(Object* self, std::int32_t unit) { return _ZN6icu_6810UCharsTrie5firstEi_nid_postfix(self, unit); }
    static std::int32_t Next(Object* self, std::int32_t unit) { return _ZN6icu_6810UCharsTrie4nextEi_nid_postfix(self, unit); }
    static std::int32_t NextText(Object* self, const Text& text, std::int32_t length) {
        const char16_t* const pointer = text.c_str();
        return _ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(self, &pointer, length);
    }
    static std::int32_t HostNextText(Host& host, const Text& text, std::int32_t length) { return host.next(icu::ConstChar16Ptr(text.c_str()), length); }
    static std::int32_t NextNode(Object* self, const Unit* units, std::int32_t unit) { return _ZN6icu_6810UCharsTrie8nextImplEPKDsi_nid_postfix(self, units, unit); }
    static std::int32_t Branch(Object* self, const Unit* units, std::int32_t length, std::int32_t unit) { return _ZN6icu_6810UCharsTrie10branchNextEPKDsii_nid_postfix(self, units, length, unit); }
    static bool Unique(const Unit* units, std::int32_t* value, bool have = false) { return _ZN6icu_6810UCharsTrie15findUniqueValueEPKDsaRi_nid_postfix(units, have ? 1 : 0, value) != 0; }
    static const Unit* UniqueInBranch(const Unit* units, std::int32_t length, std::int32_t* value) { return _ZN6icu_6810UCharsTrie25findUniqueValueFromBranchEPKDsiaRi_nid_postfix(units, length, 0, value); }
    static std::int32_t Value(const Unit* position) {
        if ((*position & 0x8000) != 0) return _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(position + 1, *position & 0x7fff);
        std::int32_t value = 0;
        static_cast<void>(Unique(position, &value));
        return value;
    }
    static Object* Restore(Object* self, std::uint64_t state) { return _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(self, state); }

    static std::u16string HostUnits(const Host& host) {
        HostOutput output;
        static_cast<void>(host.getNextUChars(output));
        return output.text;
    }

    static void CompareNextUnits(const Host& host, const Object* self) {
        HostOutput expected;
        GuestOutput output{OutputMethods.data(), {}};
        Require(host.getNextUChars(expected) == _ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(self, reinterpret_cast<Icu::GuestAppendable*>(&output)));
        Require(output.text == expected.text && output.reserved == expected.reserved);
    }

    static std::u16string BranchUnits(const Unit* units, std::int32_t length) {
        GuestOutput output{OutputMethods.data(), {}};
        _ZN6icu_6810UCharsTrie19getNextBranchUCharsEPKDsiRNS_10AppendableE_nid_postfix(units, length, reinterpret_cast<Icu::GuestAppendable*>(&output));
        return output.text;
    }
};

template<typename Api>
void CompareState(const typename Api::Host& host, typename Api::Object* self, std::int32_t hostResult, std::int32_t result) {
    Require(hostResult == result);
    Require(static_cast<std::int32_t>(host.current()) == Api::Current(self));
    if (host.current() == USTRINGTRIE_NO_MATCH) {
        Require(self->position == nullptr);
        return;
    }
    const auto state = host.getState64();
    Require(static_cast<std::int32_t>(state >> 59) - 2 == self->remaining);
    Require(self->position == self->units + (state & ((std::uint64_t{1} << 59) - 1)));
    typename Api::Object restored{};
    Api::Construct(&restored, self->units);
    Require(Api::Restore(&restored, state) == &restored && restored.position == self->position && restored.remaining == self->remaining);
    if constexpr (std::is_same_v<Api, BytesApi>) Require(_ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(self) == state);
    if (USTRINGTRIE_HAS_VALUE(hostResult)) Require(host.getValue() == Api::Value(self->position));
    Api::CompareNextUnits(host, self);
    std::int32_t expected = 0x5a5a5a5a, unique = 0x5a5a5a5a;
    Require((host.hasUniqueValue(expected) != 0) == Api::Unique(self->position + self->remaining + 1, &unique));
    Require(expected == unique);
}

template<typename Api>
std::map<typename Api::Text, std::int32_t> Entries(std::mt19937& random, std::size_t count, std::uint32_t alphabet, std::size_t longest, bool sameValue) {
    std::map<typename Api::Text, std::int32_t> entries;
    const auto common = static_cast<std::int32_t>(random());
    while (entries.size() < count) {
        typename Api::Text text;
        const auto length = 1 + random() % longest;
        for (std::size_t index = 0; index < length; ++index) {
            const auto wide = random() % 16u == 0u ? random() % (sizeof(typename Api::Unit) == 1 ? 0x100u : 0x10000u) : 'a' + random() % alphabet;
            text.push_back(static_cast<typename Api::Text::value_type>(wide));
        }
        entries.emplace(std::move(text), sameValue ? common : static_cast<std::int32_t>(random() >> (random() % 32u)));
    }
    return entries;
}

template<typename Api>
void CompareTrie(std::mt19937& random, const std::map<typename Api::Text, std::int32_t>& entries, UStringTrieBuildOption option, std::size_t samples) {
    using Unit = typename Api::Unit;
    const auto units = Api::Build(entries, option);
    std::vector<typename Api::Text> texts;
    for (const auto& entry : entries) texts.push_back(entry.first);
    for (std::size_t sample = 0; sample < samples; ++sample) {
        auto text = texts[random() % texts.size()];
        const auto change = random() % 4u;
        if (change == 1u) text[random() % text.size()] = static_cast<typename Api::Text::value_type>(random());
        if (change == 2u) text += texts[random() % texts.size()];
        if (change == 3u) text.resize(random() % (text.size() + 1));
        typename Api::Host host(units.data());
        typename Api::Object self{};
        Api::Construct(&self, units.data());
        Require(self.owned == nullptr && self.units == units.data() && self.position == units.data() && self.remaining == -1);
        CompareState<Api>(host, &self, host.current(), Api::Current(&self));
        for (std::size_t index = 0; index < text.size(); ++index) {
            const std::int32_t unit = text[index];
            const auto hostResult = index == 0 ? host.first(unit) : host.next(unit);
            CompareState<Api>(host, &self, hostResult, index == 0 ? Api::First(&self, unit) : Api::Next(&self, unit));
        }
        for (const auto split : {std::size_t{0}, random() % (text.size() + 1)}) {
            for (const bool terminated : {false, true}) {
                host.reset();
                Api::Construct(&self, units.data());
                for (const auto& part : {text.substr(0, split), text.substr(split)}) {
                    const auto length = terminated ? -1 : static_cast<std::int32_t>(part.size());
                    const auto hostResult = Api::HostNextText(host, part, length);
                    CompareState<Api>(host, &self, hostResult, Api::NextText(&self, part, length));
                }
            }
        }
        typename Api::Object copy{};
        copy.owned = &copy;
        Api::Copy(&copy, &self);
        Require(copy.owned == nullptr && copy.units == self.units && copy.position == self.position && copy.remaining == self.remaining);
    }
    const Unit* root = units.data();
    if (*root >= Api::MinLinearMatch) return;
    const auto length = *root == 0 ? root[1] + 1 : *root + 1;
    const auto* const branch = root + (*root == 0 ? 2 : 1);
    typename Api::Host host(units.data());
    const auto children = Api::BranchUnits(branch, length);
    Require(static_cast<std::int32_t>(children.size()) == length && children == Api::HostUnits(host));
    for (const auto child : children) {
        for (std::int32_t unit = static_cast<Unit>(child) - 1; unit <= static_cast<Unit>(child) + 1; ++unit) {
            if (unit < 0) continue;
            typename Api::Object first{nullptr, root, root, -1}, second{nullptr, root, root, -1};
            const auto expected = static_cast<std::int32_t>(host.first(unit));
            Require(Api::NextNode(&first, root, unit) == expected && Api::Branch(&second, branch, length - 1, unit) == expected);
            Require(first.position == second.position);
            Require((expected != USTRINGTRIE_NO_MATCH) == (children.find(static_cast<typename Api::Text::value_type>(unit)) != Api::Text::npos && unit <= std::numeric_limits<Unit>::max()));
        }
    }
    std::int32_t expected = 0, unique = 0;
    const auto* const last = Api::UniqueInBranch(branch, length, &unique);
    Require((host.reset().hasUniqueValue(expected) != 0) == (last != nullptr && Api::Unique(last, &unique, true)));
    Require(expected == unique);
}

template<typename Api>
void CompareTries(std::uint32_t seed) {
    std::mt19937 random(seed);
    for (std::uint32_t round = 0; round < 40; ++round) {
        const auto entries = Entries<Api>(random, 1 + random() % 60, 1 + random() % 26, 1 + random() % 40, round % 5u == 0u);
        for (const auto option : {USTRINGTRIE_BUILD_FAST, USTRINGTRIE_BUILD_SMALL}) CompareTrie<Api>(random, entries, option, 6);
    }
    CompareTrie<Api>(random, Entries<Api>(random, 30000, 26, 12, false), USTRINGTRIE_BUILD_FAST, 60);
}

void CheckBytesEncoding() {
    const std::array<std::uint8_t, 5> data{0xff, 0x81, 0x82, 0x83, 0x84};
    const auto* const tail = data.data() + 1;
    const std::array<std::pair<std::int32_t, std::int32_t>, 9> values{{{0x10, 0}, {0x50, 0x40}, {0x51, 0x81}, {0x6b, 0x1a81}, {0x6c, 0x8182}, {0x7d, 0x118182}, {0x7e, 0x818283}, {0x7f, static_cast<std::int32_t>(0x81828384u)}, {0x11, 1}}};
    for (const auto& [lead, value] : values) Require(_ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(tail, lead) == value);
    const std::array<std::pair<std::int32_t, std::int32_t>, 8> skips{{{0x20, 0}, {0xa1, 0}, {0xa2, 1}, {0xd7, 1}, {0xd8, 2}, {0xfb, 2}, {0xfc, 3}, {0xfe, 4}}};
    for (const auto& [lead, bytes] : skips) Require(_ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(tail, lead) == tail + bytes);
    struct Delta {
        std::array<std::uint8_t, 5> bytes;
        std::int32_t length;
        std::int32_t value;
    };
    const std::array<Delta, 7> deltas{{{{0x00}, 1, 0}, {{0xbf}, 1, 0xbf}, {{0xc0, 0xc0}, 2, 0xc0}, {{0xef, 0xff}, 2, 0x2fff}, {{0xf0, 0x30, 0x01}, 3, 0x3001}, {{0xfe, 0x0e, 0x01, 0x02}, 4, 0x0e0102}, {{0xff, 0x01, 0x02, 0x03, 0x04}, 5, 0x01020304}}};
    for (const auto& delta : deltas) {
        const auto* const bytes = delta.bytes.data();
        Require(_ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(bytes) == bytes + delta.length);
        Require(reinterpret_cast<std::uintptr_t>(_ZN6icu_689BytesTrie11jumpByDeltaEPKh_nid_postfix(bytes)) == reinterpret_cast<std::uintptr_t>(bytes) + static_cast<std::uintptr_t>(delta.length) + static_cast<std::uintptr_t>(delta.value));
    }
}

void CheckUCharsEncoding() {
    const std::array<char16_t, 2> tail{0x8001, 0x9002};
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(tail.data(), 0x3fff) == 0x3fff);
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(tail.data(), 0x4002) == 0x28001);
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(tail.data(), 0x7fff) == static_cast<std::int32_t>(0x80019002u));
    Require(_ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(0x8040) == USTRINGTRIE_FINAL_VALUE);
    Require(_ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(0x40) == USTRINGTRIE_INTERMEDIATE_VALUE);
    const std::array<std::pair<std::array<char16_t, 3>, std::pair<std::int32_t, std::int32_t>>, 4> deltas{{{{0x0005}, {1, 5}}, {{0xfbff}, {1, 0xfbff}}, {{0xfc01, 0x0002}, {2, 0x10002}}, {{0xffff, 0x0100, 0x0003}, {3, 0x1000003}}}};
    for (const auto& [units, expected] : deltas) Require(reinterpret_cast<std::uintptr_t>(_ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(units.data())) == reinterpret_cast<std::uintptr_t>(units.data()) + static_cast<std::uintptr_t>(expected.first + expected.second) * sizeof(char16_t));
}

void CheckCodePoints() {
    const auto units = UCharsApi::Build({{u"\U0001f600x", 7}, {u"a\U0001f601", 9}, {std::u16string(1, char16_t{0xd83d}), 11}}, USTRINGTRIE_BUILD_FAST);
    for (const std::int32_t first : {0x1f600, 0x1f601, 0x61, 0xd83d, 0x10ffff, -1}) {
        for (const std::int32_t second : {0x78, 0x1f601, 0x1f600, 0xde00}) {
            icu::UCharsTrie host(units.data());
            Icu::UCharsTrieObject self{nullptr, units.data(), units.data(), -1};
            CompareState<UCharsApi>(host, &self, host.firstForCodePoint(first), _ZN6icu_6810UCharsTrie17firstForCodePointEi_nid_postfix(&self, first));
            CompareState<UCharsApi>(host, &self, host.nextForCodePoint(second), _ZN6icu_6810UCharsTrie16nextForCodePointEi_nid_postfix(&self, second));
        }
    }
}

std::vector<void*> released;

void* APS5_VABI Allocate(const void*, std::size_t size) { return std::malloc(size); }
void* APS5_VABI Reallocate(const void*, void*, std::size_t) { std::abort(); }
void APS5_VABI Release(const void*, void* block) { released.push_back(block); }

void CheckObjects() {
    const std::uint8_t units = 0x21;
    std::uint8_t owned[4]{};
    Icu::BytesTrieObject bytes{};
    _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(&bytes, owned, &units);
    Require(bytes.owned == owned && bytes.units == &units && bytes.position == &units && bytes.remaining == -1);
    _ZN6icu_689BytesTrie4stopEv_nid_postfix(&bytes);
    Require(bytes.position == nullptr && _ZNK6icu_689BytesTrie7currentEv_nid_postfix(&bytes) == USTRINGTRIE_NO_MATCH);
    Require(_ZN6icu_689BytesTrie4nextEi_nid_postfix(&bytes, 'a') == USTRINGTRIE_NO_MATCH);
    Icu::UCharsTrieObject text{owned + 1, u"", u"", -1};
    _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(&text);
    Require(text.position == nullptr);
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    _ZN6icu_689BytesTrieD1Ev_nid_postfix(&bytes);
    bytes.owned = owned + 2;
    _ZN6icu_689BytesTrieD2Ev_nid_postfix(&bytes);
    _ZN6icu_6810UCharsTrieD1Ev_nid_postfix(&text);
    text.owned = owned + 3;
    _ZN6icu_6810UCharsTrieD2Ev_nid_postfix(&text);
    Require(released == std::vector<void*>{owned, owned + 2, owned + 1, owned + 3});

    GuestSink sink{SinkMethods.data(), {}};
    _ZN6icu_689BytesTrie6appendERNS_8ByteSinkEi_nid_postfix(reinterpret_cast<Icu::LocaleByteSink*>(&sink), 0x1e9);
    Require(sink.text == "\xe9");

    Icu::BytesTrieIteratorObject from{}, to{};
    std::memset(&from, 0x3c, sizeof(from));
    Require(_ZN6icu_689BytesTrie8IteratoraSERKS1__nid_postfix(&to, &from) == &to && std::memcmp(&to, &from, sizeof(to)) == 0);
    const Icu::UCharsTrieIteratorObject iterator{};
    Require(_ZNK6icu_6810UCharsTrie8Iterator9getStringEv_nid_postfix(&iterator) == iterator.string);
}

template<typename Call>
void RequireFault(Call call, std::source_location location = std::source_location::current()) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, location);
}

void CheckFaults() {
    const std::uint8_t units[]{0x10, 'a', 0x21};
    Icu::BytesTrieObject bytes{nullptr, units, units, -1};
    Icu::UCharsTrieObject text{nullptr, nullptr, nullptr, -1};
    RequireFault([&] { _ZN6icu_689BytesTrieC1EPKv_nid_postfix(nullptr, units); });
    RequireFault([&] { _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(&bytes, nullptr); });
    RequireFault([] { static_cast<void>(_ZN6icu_689BytesTrie4nextEi_nid_postfix(nullptr, 'a')); });
    RequireFault([&] { static_cast<void>(_ZN6icu_689BytesTrie4nextEPKci_nid_postfix(&bytes, nullptr, 1)); });
    RequireFault([&] { static_cast<void>(_ZNK6icu_689BytesTrie12getNextBytesERNS_8ByteSinkE_nid_postfix(&bytes, nullptr)); });
    RequireFault([&] { static_cast<void>(_ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(units, 0, nullptr)); });
    RequireFault([&] { static_cast<void>(_ZN6icu_6810UCharsTrie5firstEi_nid_postfix(&text, 'a')); });
    RequireFault([&] { static_cast<void>(_ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(&text, nullptr, 1)); });
    RequireFault([] { _ZN6icu_6810UCharsTrieD1Ev_nid_postfix(nullptr); });
    const std::array<const void*, 8> noMethods{};
    GuestOutput output{noMethods.data(), {}};
    const char16_t linear[]{0x30, u'a', 0x8000}, branch[]{0x01, u'a', 0x8000, u'b', 0x8000};
    for (const auto* const trie : {linear, branch}) {
        const Icu::UCharsTrieObject object{nullptr, trie, trie, -1};
        RequireFault([&] { static_cast<void>(_ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(&object, reinterpret_cast<Icu::GuestAppendable*>(&output))); });
    }
}

}

int main() {
    CompareTries<BytesApi>(0x1231u);
    CompareTries<UCharsApi>(0x3112u);
    CheckBytesEncoding();
    CheckUCharsEncoding();
    CheckCodePoints();
    CheckObjects();
    CheckFaults();
    std::printf("ICU string trie checks passed\n");
    return 0;
}
