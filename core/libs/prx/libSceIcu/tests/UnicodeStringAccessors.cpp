#include "prx/libSceIcu/UnicodeStringAccessors.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <cstring>
#include <string>
#include <string_view>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU UnicodeString accessor check failed at line %u\n", location.line());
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

GuestString Stack(std::u16string_view text) {
    GuestString string;
    string.Set<std::int16_t>(8, static_cast<std::int16_t>((text.size() << 5) | 2));
    std::memcpy(string.raw + 10, text.data(), text.size() * sizeof(char16_t));
    return string;
}

GuestString Alias(std::u16string_view text) {
    GuestString string;
    const bool large = text.size() > 0x3ff;
    string.Set<std::int16_t>(8, static_cast<std::int16_t>((large ? 0xffe0 : text.size() << 5) | 8));
    if (large) string.Set<std::int32_t>(12, static_cast<std::int32_t>(text.size()));
    string.Set<std::int32_t>(16, static_cast<std::int32_t>(text.size()));
    string.Set<const char16_t*>(24, text.data());
    return string;
}

void Lengths() {
    const GuestString shortString = Stack(u"abc");
    Require(_ZNK6icu_6813UnicodeString6lengthEv_nid_postfix(&shortString) == 3);
    Require(_ZNK6icu_6813UnicodeString14hasShortLengthEv_nid_postfix(&shortString) == 1);
    const std::u16string text(0x400, u'x');
    const GuestString longString = Alias(text);
    Require(_ZNK6icu_6813UnicodeString6lengthEv_nid_postfix(&longString) == 0x400);
    Require(_ZNK6icu_6813UnicodeString14hasShortLengthEv_nid_postfix(&longString) == 0);
}

void Units() {
    const std::u16string text = u"hello";
    GuestString string = Stack(text);
    Require(_ZN6icu_6813UnicodeString13getArrayStartEv_nid_postfix(&string) == reinterpret_cast<char16_t*>(string.raw + 10));
    for (std::int32_t index = 0; index < 5; ++index) Require(_ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(&string, index) == text[index]);
    Require(_ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(&string, 5) == 0xffff);
    Require(_ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(&string, -1) == 0xffff);
    string = Alias(text);
    Require(_ZN6icu_6813UnicodeString13getArrayStartEv_nid_postfix(&string) == text.data());
    Require(_ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(&string, 4) == u'o');
}

void Writability() {
    struct {
        std::int32_t references = 1;
        char16_t text[4]{};
    } shared;
    GuestString string;
    string.Set<const char16_t*>(24, shared.text);
    const struct {
        std::int16_t flags;
        bool writable;
        bool bufferWritable;
    } cases[] = {{0, true, true}, {1, false, false}, {2, true, true}, {4, true, true}, {8, true, false}, {16, false, false}, {18, false, false}};
    for (const auto& value : cases) {
        string.Set(8, value.flags);
        Require(_ZNK6icu_6813UnicodeString10isWritableEv_nid_postfix(&string) == value.writable);
        Require(_ZNK6icu_6813UnicodeString16isBufferWritableEv_nid_postfix(&string) == value.bufferWritable);
    }
    shared.references = 2;
    string.Set<std::int16_t>(8, 4);
    Require(_ZNK6icu_6813UnicodeString10isWritableEv_nid_postfix(&string) == 1);
    Require(_ZNK6icu_6813UnicodeString16isBufferWritableEv_nid_postfix(&string) == 0);
}

void Arrays() {
    char16_t buffer[4]{};
    GuestString string;
    string.Set<std::int16_t>(8, 0x7fe4);
    string.Set<std::int32_t>(12, 77);
    _ZN6icu_6813UnicodeString8setArrayEPDsii_nid_postfix(&string, buffer, 3, 4);
    Require(string.Get<std::int16_t>(8) == ((3 << 5) | 4) && string.Get<std::int32_t>(12) == 77);
    Require(string.Get<std::int32_t>(16) == 4 && string.Get<char16_t*>(24) == buffer);
    _ZN6icu_6813UnicodeString8setArrayEPDsii_nid_postfix(&string, buffer, 0x400, 0x500);
    Require(string.Get<std::uint16_t>(8) == 0xffe4 && string.Get<std::int32_t>(12) == 0x400);
    Require(string.Get<std::int32_t>(16) == 0x500 && string.Get<char16_t*>(24) == buffer);
}

void Unreadable() {
    RequireRejected([] { _ZNK6icu_6813UnicodeString6lengthEv_nid_postfix(Unmapped<void>()); });
    RequireRejected([] { _ZN6icu_6813UnicodeString8setArrayEPDsii_nid_postfix(Unmapped<void>(), nullptr, 0, 0); });
    GuestString string = Alias(u"abc");
    string.Set<const char16_t*>(24, Unmapped<char16_t>());
    RequireRejected([&] { _ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(&string, 0); });
}

}

int main() {
    Lengths();
    Units();
    Writability();
    Arrays();
    Unreadable();
}
