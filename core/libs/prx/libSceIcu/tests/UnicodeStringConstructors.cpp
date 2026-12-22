#include "prx/libSceIcu/UnicodeStringConstructors.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <cstring>
#include <vector>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU UnicodeString constructor check failed at line %u\n", location.line());
    std::abort();
}

template<class TCall>
void RequireRejected(TCall call, std::source_location location = std::source_location::current()) {
    errno = 77;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(errno == 77, location);
        return;
    }
    Require(false, location);
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{0x1000});
}

struct alignas(8) GuestString {
    unsigned char raw[64]{};

    template<class TValue>
    void Set(std::size_t offset, TValue value) {
        std::memcpy(raw + offset, &value, sizeof(value));
    }

    template<class TValue>
    TValue Get(std::size_t offset) const {
        TValue value;
        std::memcpy(&value, raw + offset, sizeof(value));
        return value;
    }
};

GuestString Filled() {
    GuestString string;
    std::memset(string.raw, 0x5a, sizeof(string.raw));
    return string;
}

void RequireEmpty(const GuestString& string) {
    GuestString expected = Filled();
    expected.Set<std::int16_t>(8, 2);
    Require(std::memcmp(string.raw, expected.raw, sizeof(string.raw)) == 0);
}

void Empty() {
    std::vector<GuestString> strings(6, Filled());
    _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(&strings[0]);
    _ZN6icu_6813UnicodeStringC2EDn_nid_postfix(&strings[1], nullptr);
    _ZN6icu_6813UnicodeStringC1EDni_nid_postfix(&strings[2], nullptr, 5);
    _ZN6icu_6813UnicodeStringC2EDni_nid_postfix(&strings[3], nullptr, 5);
    _ZN6icu_6813UnicodeStringC2EDnii_nid_postfix(&strings[4], nullptr, 5, 6);
    _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&strings[5], nullptr, -9, -9);
    for (const GuestString& string : strings) RequireEmpty(string);
}

void Aliasing() {
    std::vector<std::uint16_t> buffer(0x500, 1);
    buffer[7] = 0;
    GuestString string = Filled();
    _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&string, buffer.data(), 9, 10);
    Require(string.Get<std::int16_t>(8) == 9 << 5 && string.Get<std::int32_t>(16) == 10 && string.Get<std::uint16_t*>(24) == buffer.data());
    _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&string, buffer.data(), -1, 10);
    Require(string.Get<std::int16_t>(8) == 7 << 5 && string.Get<std::int32_t>(16) == 10);
    _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&string, buffer.data(), -1, 6);
    Require(string.Get<std::int16_t>(8) == 6 << 5 && string.Get<std::int32_t>(16) == 6);
    _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&string, buffer.data(), 0x3ff, 0x500);
    Require(string.Get<std::int16_t>(8) == 0x3ff << 5);
    _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&string, buffer.data(), 0x400, 0x500);
    Require(string.Get<std::uint16_t>(8) == 0xffe0 && string.Get<std::int32_t>(12) == 0x400 && string.Get<std::int32_t>(16) == 0x500);
}

void Bogus() {
    std::uint16_t buffer[4]{};
    const struct {
        std::int32_t length;
        std::int32_t capacity;
    } cases[] = {{-2, 4}, {0, -1}, {4, 3}};
    for (const auto& value : cases) {
        GuestString string = Filled();
        _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&string, buffer, value.length, value.capacity);
        Require(string.Get<std::int16_t>(8) == 1 && string.Get<std::int32_t>(12) == 0x5a5a5a5a);
        Require(string.Get<std::int32_t>(16) == 0 && !string.Get<std::uint16_t*>(24));
    }
}

void Unreadable() {
    GuestString string;
    RequireRejected([] { _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(Unmapped<void>()); });
    RequireRejected([&] { _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(&string, Unmapped<std::uint16_t>(), -1, 4); });
}

}

int main() {
    Empty();
    Aliasing();
    Bogus();
    Unreadable();
}
