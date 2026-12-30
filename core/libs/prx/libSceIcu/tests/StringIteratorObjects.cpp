#include "prx/libSceIcu/CanonicalIteratorObject.hpp"
#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/StringIteratorObjects.hpp"
#include "unicode/appendable.h"
#include "unicode/schriter.h"
#include "unicode/unistr.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>

#define ITERATOR(name) _ZN6icu_6823StringCharacterIterator##name##_nid_postfix
#define APPENDABLE(name) _ZN6icu_6823UnicodeStringAppendable##name##_nid_postfix
#define STRING(name) _ZN6icu_6813UnicodeString##name##_nid_postfix

namespace {

using Guest = Icu::StringCharacterIterator;

std::size_t liveBlocks = 0;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU string iterator check failed at line %u\n", location.line());
    std::abort();
}

void* APS5_VABI Allocate(const void*, std::size_t size) {
    ++liveBlocks;
    return std::malloc(size);
}
void* APS5_VABI Reallocate(const void*, void*, std::size_t) { std::abort(); }
void APS5_VABI Release(const void*, void* block) {
    if (block == nullptr) return;
    --liveBlocks;
    std::free(block);
}

std::u16string Content(const Icu::UnicodeString& string) {
    const auto length = string.stack.flags >= 0 ? string.stack.flags >> 5 : string.heap.length;
    return std::u16string((string.stack.flags & 2) != 0 ? string.stack.buffer : string.heap.array, static_cast<std::size_t>(length));
}

std::u16string Content(const icu::UnicodeString& string) {
    return std::u16string(string.getBuffer(), static_cast<std::size_t>(string.length()));
}

template<typename Result, typename... Arguments>
Result Call(const Guest& guest, std::size_t slot, Arguments... arguments) {
    return reinterpret_cast<Result (APS5_VABI*)(const Guest*, Arguments...)>(guest.methods[slot])(&guest, arguments...);
}

void Compare(icu::StringCharacterIterator& host, Guest& guest, std::source_location location = std::source_location::current()) {
    Require(host.startIndex() == guest.begin && host.endIndex() == guest.end && host.getIndex() == guest.position && host.getLength() == guest.textLength, location);
    icu::UnicodeString expected;
    host.getText(expected);
    Icu::UnicodeString result;
    STRING(C1EPKDs)(&result, u"previous");
    Call<void>(guest, 26, &result);
    Require(Content(result) == Content(expected), location);
    STRING(D1Ev)(&result);
    Require((guest.text == nullptr && guest.textLength == 0) || guest.text == ((guest.string.stack.flags & 2) != 0 ? guest.string.stack.buffer : guest.string.heap.array), location);
    host.first32();
    static_cast<void>(Call<std::int32_t>(guest, 11));
    for (int step = 0; step < 200 && host.hasNext(); ++step) {
        Require(host.current32() == Call<std::int32_t>(guest, 18), location);
        Require(host.next32() == Call<std::int32_t>(guest, 20) && host.getIndex() == guest.position, location);
    }
    Require((host.hasNext() != 0) == (Call<std::int8_t>(guest, 7) != 0) && host.hashCode() == Call<std::int32_t>(guest, 4), location);
}

void CheckIterators() {
    std::mt19937 random(0x1231u);
    for (int round = 0; round < 400; ++round) {
        std::u16string text(random() % (round % 2 == 0 ? 20 : 80), u'\0');
        for (auto& unit : text) unit = std::array<char16_t, 5>{u'a', 0xd83d, 0xde00, u'z', 0x20ac}[random() % 5];
        const icu::UnicodeString hostText(text.data(), static_cast<std::int32_t>(text.size()));
        Icu::UnicodeString guestText;
        STRING(C1EPKDsi)(&guestText, text.data(), static_cast<std::int32_t>(text.size()));
        const auto index = [&] { return static_cast<std::int32_t>(random() % (text.size() + 6)) - 3; };
        const auto begin = index(), end = index(), position = index();
        Guest first, second, third, empty;
        for (auto* const guest : {&first, &second, &third, &empty}) std::memset(guest, 0xa5, sizeof(*guest));
        icu::StringCharacterIterator hostFirst(hostText), hostSecond(hostText, position), hostThird(hostText, begin, end, position), hostEmpty(u"", 0);
        ITERATOR(C1ERKNS_13UnicodeStringE)(&first, &guestText);
        ITERATOR(C2ERKNS_13UnicodeStringEi)(&second, &guestText, position);
        ITERATOR(C1ERKNS_13UnicodeStringEiii)(&third, &guestText, begin, end, position);
        ITERATOR(C1Ev)(&empty);
        STRING(D1Ev)(&guestText);
        Guest copy;
        ITERATOR(C2ERKS0_)(&copy, &third);
        auto* const clone = Call<Guest*>(third, 8);
        Require(Call<std::int8_t>(third, 3, &copy) == 1 && Call<std::int8_t>(third, 3, clone) == 1 && Call<std::int8_t>(third, 3, &third) == 1);
        Require((hostSecond == hostThird) == (Call<std::int8_t>(second, 3, &third) != 0));
        Require(Call<const void*>(third, 2) == _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix());
        icu::StringCharacterIterator hostCopy(hostThird);
        Compare(hostFirst, first);
        Compare(hostSecond, second);
        Compare(hostThird, third);
        Compare(hostCopy, copy);
        Compare(hostEmpty, empty);
        Icu::UnicodeString base;
        STRING(C1Ev)(&base);
        _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(&first, &base);
        Require(Content(base) == text);
        hostEmpty.setText(hostText);
        ITERATOR(7setTextERKNS_13UnicodeStringE)(&empty, &base);
        Compare(hostEmpty, empty);
        STRING(D1Ev)(&base);
        Call<void>(*clone, 1);
        for (auto* const guest : {&first, &second, &third, &empty, &copy}) Call<void>(*guest, 0);
    }
}

void CheckAppendable() {
    std::mt19937 random(0x3112u);
    icu::UnicodeString hostText;
    Icu::UnicodeString guestText;
    STRING(C1Ev)(&guestText);
    icu::UnicodeStringAppendable host(hostText);
    Icu::UnicodeStringAppendable original, guest;
    APPENDABLE(C2ERNS_13UnicodeStringE)(&original, &guestText);
    APPENDABLE(C1ERKS0_)(&guest, &original);
    Require(guest.string == &guestText && guest.methods == original.methods);
    for (int step = 0; step < 2000; ++step) {
        const auto unit = static_cast<char16_t>(random());
        const auto point = static_cast<std::int32_t>(random() % 0x120000);
        const auto number = static_cast<std::int32_t>(random() % 60) - 2;
        const std::u16string text(random() % 20, u't');
        switch (random() % 6) {
        case 0: Require((host.appendCodeUnit(unit) != 0) == (APPENDABLE(14appendCodeUnitEDs)(&guest, unit) != 0)); break;
        case 1: Require((host.appendCodePoint(point) != 0) == (APPENDABLE(15appendCodePointEi)(&guest, point) != 0)); break;
        case 2: Require((host.appendString(text.c_str(), -1) != 0) == (APPENDABLE(12appendStringEPKDsi)(&guest, text.c_str(), -1) != 0)); break;
        case 3: Require((host.reserveAppendCapacity(number) != 0) == (APPENDABLE(21reserveAppendCapacityEi)(&guest, number) != 0)); break;
        case 4: {
            char16_t hostScratch[40], scratch[40];
            std::int32_t hostCapacity = -1, capacity = -1;
            const auto hint = number + static_cast<std::int32_t>(random() % 100);
            auto* const hostBuffer = host.getAppendBuffer(number, hint, hostScratch, 40, &hostCapacity);
            auto* const buffer = APPENDABLE(15getAppendBufferEiiPDsiPi)(&guest, number, hint, scratch, 40, &capacity);
            Require(hostCapacity == capacity && (hostBuffer == nullptr) == (buffer == nullptr) && (hostBuffer == hostScratch) == (buffer == scratch));
            if (buffer == nullptr) break;
            hostBuffer[0] = buffer[0] = u'b';
            host.appendString(hostBuffer, 1);
            APPENDABLE(12appendStringEPKDsi)(&guest, buffer, 1);
            break;
        }
        default: if (hostText.length() > 300) { hostText.remove(); STRING(6removeEv)(&guestText); } break;
        }
        Require(Content(hostText) == Content(guestText));
    }
    hostText.setToBogus();
    STRING(10setToBogusEv)(&guestText);
    Require(host.appendCodeUnit(u'a') == 0 && APPENDABLE(14appendCodeUnitEDs)(&guest, u'a') == 0);
    APPENDABLE(D1Ev)(&guest);
    auto* const heap = static_cast<Icu::UnicodeStringAppendable*>(uprv_malloc_nid_postfix(sizeof(Icu::UnicodeStringAppendable)));
    APPENDABLE(C2ERKS0_)(heap, &original);
    APPENDABLE(D0Ev)(heap);
}

template<typename Function>
void RequireFault(Function function, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, location);
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    CheckIterators();
    CheckAppendable();
    Require(liveBlocks == 0);
    RequireFault([] { ITERATOR(C1ERKNS_13UnicodeStringE)(nullptr, nullptr); });
    RequireFault([] { static_cast<void>(APPENDABLE(14appendCodeUnitEDs)(nullptr, u'a')); });
    std::printf("ICU string iterator checks passed\n");
    return 0;
}
