#include "prx/libSceNKWebKit/include/SerializedScriptValueExports.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

using NKWebKit::WtfAbi::String;
using WebCore::SerializedScriptValue;
constexpr auto ToString = _ZN7WebCore21SerializedScriptValue8toStringEv;

struct Prefix {
    std::uint32_t references;
    std::uint32_t padding;
    const std::uint8_t* data;
    unsigned capacity;
    unsigned size;
};

static_assert(sizeof(Prefix) == 24 && offsetof(Prefix, data) == 8 && offsetof(Prefix, size) == 20);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "SerializedScriptValue check failed at line %u\n", location.line());
    std::abort();
}

String Decode(const std::uint8_t* data, unsigned size) {
    Prefix value{3, 0x55555555, data, size + 16, size};
    const Prefix before = value;
    auto result = ToString(reinterpret_cast<SerializedScriptValue*>(&value));
    Require(!std::memcmp(&value, &before, sizeof(value)));
    return result;
}

void CheckString(const String& string, std::u16string_view expected, bool narrow) {
    Require(string.impl && string.impl->length == expected.size());
    if (expected.empty()) return;
    Require(string.impl->refCount == 2 && !!(string.impl->hashAndFlags & 4) == narrow);
    const auto view = NKWebKit::WtfAbi::ViewOf(string.impl);
    for (unsigned i = 0; i < view.length; ++i)
        Require(NKWebKit::WtfAbi::CodeUnitAt(view, i) == expected[i]);
}

void CheckVersion(std::uint32_t sdk, std::uint8_t ceiling) {
    ProgramSdkVersion::Set(sdk);
    std::uint8_t wire[]{ceiling, 0, 0, 0, 16, 1, 0, 0, 0x80, 'q'};
    CheckString(Decode(wire, sizeof(wire)), u"q", true);
    ++wire[0];
    Require(!Decode(wire, sizeof(wire)).impl);
    wire[0] = 0;
    CheckString(Decode(wire, sizeof(wire)), u"q", true);
    wire[1] = 1;
    Require(!Decode(wire, sizeof(wire)).impl);
}

void CheckStrings() {
    std::array<std::uint8_t, 13> bytes{7, 0, 0, 0, 16, 3, 0, 0, 0x80, 'x', 0, 0xe9, '!'};
    const auto before = bytes;
    Require(!Decode(bytes.data(), 11).impl);
    const auto first = Decode(bytes.data(), bytes.size());
    const auto second = Decode(bytes.data(), bytes.size());
    Require(bytes == before);
    bytes.fill(0);
    CheckString(first, {u"x\0\u00e9", 3}, true);
    CheckString(second, {u"x\0\u00e9", 3}, true);

    std::uint8_t wide[]{7, 0, 0, 0, 16, 3, 0, 0, 0, 'A', 0, 0, 0xd8, 0x2d, 0x4e};
    constexpr char16_t expected[]{u'A', 0xd800, u'\u4e2d'};
    for (unsigned i = 0; i < sizeof(wide); ++i) Require(!Decode(wide, i).impl);
    CheckString(Decode(wide, sizeof(wide)), {expected, 3}, false);
    wide[5] = 1;
    CheckString(Decode(wide, sizeof(wide)), u"A", false);
    wide[5] = 0;
    CheckString(Decode(wide, 9), u"", true);
    wide[8] = 0x80;
    CheckString(Decode(wide, 9), u"", true);
    wide[4] = 17;
    Require(!Decode(wide, 5).impl && !Decode(wide, sizeof(wide)).impl);
    wide[4] = 0xff;
    Require(!Decode(wide, sizeof(wide)).impl);
    Require(!Decode(nullptr, 0).impl);
}

template<typename Operation>
void CheckUnreadable(Operation operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false);
}

void CheckBoundaries() {
    GuestPages storage;
    GuestPages wire;
    const std::uint8_t bytes[]{7, 0, 0, 0, 16, 1, 0, 0, 0x80, 'z'};
    auto* data = wire.LastBytes(sizeof(bytes));
    std::memcpy(data, bytes, sizeof(bytes));
    Prefix prefix{1, 0, data, 64, 64};
    auto* object = storage.LastBytes(sizeof(prefix));
    std::memcpy(object, &prefix, sizeof(prefix));
    storage.MakeReadOnly();
    CheckString(ToString(reinterpret_cast<SerializedScriptValue*>(object)), u"z", true);
    data[5] = 2;
    Require(!Decode(data, sizeof(bytes)).impl);
    CheckUnreadable([&] { Decode(data, sizeof(bytes) + 1); });
    data[5] = data[6] = data[7] = 0xff;
    data[8] = 0xbf;
    Require(!Decode(data, 0x40000008u).impl);
    const std::uint8_t wrongTag[]{7, 0, 0, 0, 17};
    std::memcpy(wire.LastBytes(5), wrongTag, sizeof(wrongTag));
    Require(!Decode(wire.LastBytes(5), 64).impl);
    std::memset(wire.LastBytes(4), 0xff, 4);
    wire.MakeReadOnly();
    Require(!Decode(wire.LastBytes(4), 64).impl);
    CheckUnreadable([&] { Decode(wire.LastBytes(0), 4); });
    CheckUnreadable([&] { ToString(reinterpret_cast<SerializedScriptValue*>(storage.LastBytes(16))); });
    CheckUnreadable([] { Decode(nullptr, 9); });
    CheckUnreadable([] { ToString(nullptr); });
}

}

int main() {
    CheckVersion(0x02000000, 7);
    CheckVersion(0x05ffffff, 7);
    CheckVersion(0x06000000, 10);
    CheckVersion(0x08ffffff, 10);
    CheckVersion(0x09000000, 13);
    CheckVersion(0, 10);
    CheckStrings();
    CheckBoundaries();
    return 0;
}
