#include "prx/libSceIcu/CanonicalIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/UnicodeStringObject.hpp"
#include "unicode/unistr.h"
#include "unicode/ustring.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#define STRING(name) _ZN6icu_6813UnicodeString##name##_nid_postfix
#define CONST_STRING(name) _ZNK6icu_6813UnicodeString##name##_nid_postfix

namespace {

using Guest = Icu::UnicodeString;

constexpr std::int32_t MaxLength = std::numeric_limits<std::int32_t>::max();
int currentStep = -1;
std::atomic<std::size_t> liveBlocks = 0;
bool failAllocations = false;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU UnicodeString check failed at line %u, step %d\n", location.line(), currentStep);
    std::abort();
}

void* APS5_VABI Allocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
    ++liveBlocks;
    return std::malloc(size);
}
void* APS5_VABI Reallocate(const void*, void*, std::size_t) { std::abort(); }
void APS5_VABI Release(const void*, void* block) {
    if (block == nullptr) return;
    --liveBlocks;
    std::free(block);
}

template<typename Value>
Value Field(const icu::UnicodeString& string, std::size_t offset) {
    Value value;
    std::memcpy(&value, reinterpret_cast<const char*>(&string) + offset, sizeof(value));
    return value;
}

bool OnStack(const Guest& guest) { return (guest.stack.flags & 2) != 0; }
std::int32_t Length(const Guest& guest) { return guest.stack.flags >= 0 ? guest.stack.flags >> 5 : guest.heap.length; }
std::u16string Content(const Guest& guest) {
    return std::u16string(OnStack(guest) ? guest.stack.buffer : guest.heap.array, static_cast<std::size_t>(Length(guest)));
}

void Compare(const icu::UnicodeString& host, const Guest& guest, std::source_location location = std::source_location::current()) {
    Require(Field<std::int16_t>(host, 8) == guest.stack.flags, location);
    Require(host.length() == Length(guest), location);
    if (!OnStack(guest)) Require(Field<std::int32_t>(host, 16) == guest.heap.capacity, location);
    if (host.length() == 0) return;
    Require(std::u16string_view(host.getBuffer(), static_cast<std::size_t>(host.length())) == Content(guest), location);
}

std::u16string Text(std::mt19937& random, std::size_t longest) {
    static constexpr std::array<char16_t, 16> Special{0xd83d, 0xde00, 0xdc00, 0xd800, 0xdf, 0x130, 0x3a3, 0xfb01, 0xe9, 0x5c, u'n', u'u', u'0', u'x', 0x1e9e, 0x3c2};
    std::u16string text(random() % (longest + 1), u'\0');
    for (auto& unit : text) unit = random() % 4 == 0 ? Special[random() % Special.size()] : static_cast<char16_t>(u'A' + random() % 58);
    return text;
}

std::int32_t ToUtf8(const icu::UnicodeString& host, std::int32_t start, std::int32_t length, char* target, std::int32_t capacity) {
    const auto section = host.tempSubString(start, length);
    std::int32_t written = 0;
    UErrorCode status = U_ZERO_ERROR;
    u_strToUTF8WithSub(target, capacity, &written, section.getBuffer(), section.length(), 0xfffd, nullptr, &status);
    return written;
}

struct Buffers {
    std::array<char16_t, 80> host{};
    std::array<char16_t, 80> guest{};
};

void RandomOperations(std::uint32_t seed, int steps) {
    constexpr std::size_t Count = 4;
    std::mt19937 random(seed);
    std::array<Buffers, Count> buffers;
    std::array<std::u16string, Count> aliases;
    std::array<icu::UnicodeString, Count> hosts;
    std::array<Guest, Count> guests;
    std::memset(guests.data(), 0xa5, sizeof(guests));
    for (auto& guest : guests) STRING(C1Ev)(&guest);
    for (currentStep = 0; currentStep < steps; ++currentStep) {
        const auto left = random() % Count, right = random() % Count, third = random() % Count;
        auto& host = hosts[left];
        auto& other = hosts[right];
        auto* const guest = &guests[left];
        auto* const guestOther = &guests[right];
        const auto index = [&] { return static_cast<std::int32_t>(random() % (random() % 3 == 0 ? 2000u : 40u)) - 4; };
        const auto start = index(), length = index(), first = index(), count = index();
        const auto text = Text(random, random() % 12 == 0 ? 1500 : 40);
        const auto size = static_cast<std::int32_t>(text.size());
        const auto unit = static_cast<char16_t>(random());
        const auto point = static_cast<std::int32_t>(random() % 0x120000);
        const auto inside = random() % 4 == 0 && size > 0 ? static_cast<std::int32_t>(random() % text.size()) : 0;
        const char16_t* const data = text.c_str();
        Guest* returned = guest;
        switch (random() % 45) {
        case 0: host = other; returned = STRING(aSERKS0_)(guest, guestOther); break;
        case 1: host.fastCopyFrom(other); returned = STRING(12fastCopyFromERKS0_)(guest, guestOther); break;
        case 2: host.append(data, inside, size - inside); returned = STRING(8doAppendEPKDsii)(guest, data, inside, size - inside); break;
        case 3: host.append(other, first, count); returned = STRING(6appendERKS0_ii)(guest, guestOther, first, count); break;
        case 4: host.append(unit); returned = STRING(6appendEDs)(guest, unit); break;
        case 5: host.append(static_cast<UChar32>(point)); returned = STRING(6appendEi)(guest, point); break;
        case 6: host.replace(start, length, data, inside, size - inside); returned = STRING(9doReplaceEiiPKDsii)(guest, start, length, data, inside, size - inside); break;
        case 7: host.replace(start, length, other, first, count); returned = STRING(7replaceEiiRKS0_ii)(guest, start, length, guestOther, first, count); break;
        case 8: host.replace(start, length, other); returned = STRING(7replaceEiiRKS0_)(guest, start, length, guestOther); break;
        case 9: host.replace(start, length, static_cast<UChar32>(point)); returned = STRING(7replaceEiii)(guest, start, length, point); break;
        case 10: host.replace(start, length, unit); returned = STRING(7replaceEiiDs)(guest, start, length, unit); break;
        case 11: host.insert(start, static_cast<UChar32>(point)); returned = STRING(6insertEii)(guest, start, point); break;
        case 12: host.remove(start, length); returned = STRING(6removeEii)(guest, start, length); break;
        case 13: host.remove(); returned = STRING(6removeEv)(guest); break;
        case 14: host.removeBetween(start, start + count); returned = STRING(13removeBetweenEii)(guest, start, start + count); break;
        case 15: host.retainBetween(start, start + count); returned = STRING(13retainBetweenEii)(guest, start, start + count); break;
        case 16: host.reverse(); returned = STRING(7reverseEii)(guest, 0, host.length()); break;
        case 17: host.reverse(start, length); returned = STRING(9doReverseEii)(guest, start, length); break;
        case 18: Require((host.padLeading(start, unit) != 0) == (STRING(10padLeadingEiDs)(guest, start, unit) != 0)); break;
        case 19: Require((host.padTrailing(start, unit) != 0) == (STRING(11padTrailingEiDs)(guest, start, unit) != 0)); break;
        case 20: host.setCharAt(start, unit); returned = STRING(9setCharAtEiDs)(guest, start, unit); break;
        case 21: host.setTo(unit); returned = STRING(5setToEDs)(guest, unit); break;
        case 22: if (random() % 8 == 0) { host.setToBogus(); STRING(10setToBogusEv)(guest); } break;
        case 23: host.swap(other); STRING(4swapERS0_)(guest, guestOther); break;
        case 24: if (left != right) { host = std::move(other); returned = STRING(aSEOS0_)(guest, guestOther); } break;
        case 25: {
            for (auto& string : hosts) if (string.getBuffer() >= aliases[left].data() && string.getBuffer() <= aliases[left].data() + aliases[left].size()) string.remove(0, MaxLength).append(u'k');
            for (auto& string : guests) if (!OnStack(string) && string.heap.array >= aliases[left].data() && string.heap.array <= aliases[left].data() + aliases[left].size()) { STRING(6removeEii)(&string, 0, MaxLength); STRING(6appendEDs)(&string, u'k'); }
            aliases[left] = text;
            const bool terminated = random() % 2 == 0;
            const char16_t* const pointer = aliases[left].c_str();
            const auto given = terminated && random() % 2 == 0 ? -1 : size;
            host.setTo(terminated, icu::ConstChar16Ptr(pointer), given);
            returned = STRING(5setToEaNS_14ConstChar16PtrEi)(guest, terminated, &pointer, given);
            break;
        }
        case 26: {
            const bool used = std::any_of(guests.begin(), guests.end(), [&](const Guest& string) { return !OnStack(string) && string.heap.array >= buffers[left].guest.data() && string.heap.array < buffers[left].guest.data() + buffers[left].guest.size(); });
            if (used) break;
            const auto filled = (std::min)(size, 60);
            std::copy_n(data, filled, buffers[left].host.data());
            std::copy_n(data, filled, buffers[left].guest.data());
            host.setTo(buffers[left].host.data(), filled, 80);
            returned = STRING(5setToEPDsii)(guest, buffers[left].guest.data(), filled, 80);
            break;
        }
        case 27: {
            auto* const hostBuffer = host.getBuffer(start);
            auto* const guestBuffer = STRING(9getBufferEi)(guest, start);
            Require((hostBuffer == nullptr) == (guestBuffer == nullptr));
            Compare(host, *guest);
            if (hostBuffer == nullptr) break;
            const auto filled = (std::min)({size, start, 27});
            if (filled > 0) {
                std::copy_n(data, filled, hostBuffer);
                std::copy_n(data, filled, guestBuffer);
            }
            host.append(unit);
            STRING(6appendEDs)(guest, unit);
            const bool scan = filled > 0 && filled < start && random() % 2 == 0;
            if (scan) hostBuffer[filled] = guestBuffer[filled] = 0;
            host.releaseBuffer(scan ? -1 : (std::max)(filled, 0));
            STRING(13releaseBufferEi)(guest, scan ? -1 : (std::max)(filled, 0));
            break;
        }
        case 28: {
            const auto* const hostBuffer = host.getTerminatedBuffer();
            const auto* const guestBuffer = STRING(19getTerminatedBufferEv)(guest);
            Require((hostBuffer == nullptr) == (guestBuffer == nullptr));
            if (guestBuffer != nullptr) Require(guestBuffer[Length(*guest)] == 0 && guestBuffer == STRING(13getArrayStartEv)(guest));
            break;
        }
        case 29: { const auto options = static_cast<std::uint32_t>(random() % 2); host.foldCase(options); returned = STRING(8foldCaseEj)(guest, options); break; }
        case 30: {
            std::string bytes;
            for (std::size_t offset = 0; offset < random() % 60u; ++offset) bytes.push_back(static_cast<char>(random()));
            if (random() % 2 == 0) icu::UnicodeString(data, size).toUTF8String(bytes);
            const auto expected = icu::UnicodeString::fromUTF8(icu::StringPiece(bytes.data(), static_cast<std::int32_t>(bytes.size())));
            STRING(5setToEDs)(guest, u'a');
            Require(STRING(9setToUTF8ENS_11StringPieceE)(guest, {bytes.data(), static_cast<std::int32_t>(bytes.size())}) == guest);
            Require(Content(*guest) == std::u16string_view(expected.getBuffer(), static_cast<std::size_t>(expected.length())));
            Guest empty;
            STRING(C1Ev)(&empty);
            host = icu::UnicodeString();
            returned = STRING(aSERKS0_)(guest, &empty);
            break;
        }
        case 31: host.findAndReplace(icu::UnicodeString(unit % 2 == 0 ? u"A" : u"BC"), other); { Guest old; STRING(C1EPKDs)(&old, unit % 2 == 0 ? u"A" : u"BC"); returned = STRING(14findAndReplaceERKS0_S2_)(guest, &old, guestOther); STRING(D1Ev)(&old); } if (host.length() > 5000) { host.remove(); STRING(6removeEv)(guest); } break;
        case 32: host.findAndReplace(start, length, other, 0, 1, hosts[third], first, 3); returned = STRING(14findAndReplaceEiiRKS0_iiS2_ii)(guest, start, length, guestOther, 0, 1, &guests[third], first, 3); if (host.length() > 5000) { host.remove(); STRING(6removeEv)(guest); } break;
        case 33: if (host.length() > 0 && start >= 0 && start < host.length()) { const auto limit = (std::min)(host.length(), start + 1 + (std::max)(count, 0)); host.copy(start, limit, first); STRING(4copyEiii)(guest, start, limit, first); } break;
        case 34: host.handleReplaceBetween(start, start + count, other); STRING(20handleReplaceBetweenEiiRKS0_)(guest, start, start + count, guestOther); break;
        case 35: host.extractBetween(start, start + count, other); CONST_STRING(14extractBetweenEiiRS0_)(guest, start, start + count, guestOther); break;
        case 36: host += unit; returned = STRING(pLEDs)(guest, unit); break;
        case 37: host += static_cast<UChar32>(point); returned = STRING(pLEi)(guest, point); break;
        case 38: { icu::UnicodeString temporary = other.tempSubString(start, count); Guest result; Require(CONST_STRING(13tempSubStringEii)(&result, guestOther, start, count) == &result); Compare(temporary, result); if (left != right) { host = temporary; STRING(aSERKS0_)(guest, &result); } STRING(D1Ev)(&result); break; }
        case 39: { Guest result; CONST_STRING(8unescapeEv)(&result, guestOther); const auto expected = other.unescape(); Compare(expected, result); STRING(D1Ev)(&result); break; }
        case 40: { Guest result; std::memset(&result, 0x77, sizeof(result)); STRING(C2ERKS0_ii)(&result, guestOther, start, count); Compare(icu::UnicodeString(other, start, count), result); STRING(D1Ev)(&result); break; }
        case 41: { Guest result; STRING(C1ERKS0_i)(&result, guestOther, start); Compare(icu::UnicodeString(other, start), result); STRING(D1Ev)(&result); break; }
        case 42: { Guest result; STRING(C1Eiii)(&result, start, point, count); Compare(icu::UnicodeString(start, static_cast<UChar32>(point), count), result); STRING(D1Ev)(&result); break; }
        case 43: { auto* const copy = static_cast<Guest*>(CONST_STRING(5cloneEv)(guestOther)); Compare(icu::UnicodeString(other), *copy); STRING(D0Ev)(copy); break; }
        default: host = icu::UnicodeString(data, size); { Guest result; STRING(C1EPKDsi)(&result, data, size); returned = STRING(aSEOS0_)(guest, &result); STRING(D1Ev)(&result); } break;
        }
        Require(returned == guest);
        for (std::size_t slot = 0; slot < Count; ++slot) Compare(hosts[slot], guests[slot]);

        Require(host.compare(start, length, other, first, count) == CONST_STRING(7compareEiiRKS0_ii)(guest, start, length, guestOther, first, count));
        Require(host.compare(start, length, data, 0, size) == CONST_STRING(9doCompareEiiPKDsii)(guest, start, length, data, 0, size));
        Require(host.compareCodePointOrder(start, length, data, 0, size) == CONST_STRING(23doCompareCodePointOrderEiiPKDsii)(guest, start, length, data, 0, size));
        Require(host.caseCompare(start, length, data, 0, size, 0) == CONST_STRING(11caseCompareEiiPKDsiij)(guest, start, length, data, 0, size, 0));
        Require((host == other) == (CONST_STRING(eqERKS0_)(guest, guestOther) != 0) && (host != other) == (CONST_STRING(neERKS0_)(guest, guestOther) != 0));
        const char16_t* const pointer = data;
        Require(host.compare(icu::ConstChar16Ptr(data), size) == CONST_STRING(7compareENS_14ConstChar16PtrEi)(guest, &pointer, size));
        const auto part = (std::min)(size, 2);
        Require(host.indexOf(data, 0, part, start, length) == CONST_STRING(7indexOfEPKDsiiii)(guest, data, 0, part, start, length));
        Require(host.lastIndexOf(data, 0, part, start, length) == CONST_STRING(11lastIndexOfEPKDsiiii)(guest, data, 0, part, start, length));
        Require(host.indexOf(u'B') == CONST_STRING(7indexOfEDs)(guest, u'B'));
        Require(host.lastIndexOf(u'B', start, length) == CONST_STRING(13doLastIndexOfEDsii)(guest, u'B', start, length));
        Require(host.lastIndexOf(static_cast<UChar32>(0x1f600), start, length) == CONST_STRING(13doLastIndexOfEiii)(guest, 0x1f600, start, length));
        Require((host.endsWith(data, 0, part) != 0) == (CONST_STRING(8endsWithEPKDsii)(guest, data, 0, part) != 0));
        Require(host.hashCode() == CONST_STRING(10doHashCodeEv)(guest));
        auto hostOffset = start, guestOffset = start;
        Require(host.unescapeAt(hostOffset) == CONST_STRING(10unescapeAtERi)(guest, &guestOffset) && hostOffset == guestOffset);

        std::array<char, 64> hostBytes, guestBytes;
        hostBytes.fill('#');
        guestBytes.fill('#');
        const auto capacity = static_cast<std::int32_t>(random() % 65);
        Require(ToUtf8(host, start, length, hostBytes.data(), capacity) == CONST_STRING(6toUTF8EiiPci)(guest, start, length, guestBytes.data(), capacity) && hostBytes == guestBytes);
        Require(host.extract(start, length, hostBytes.data(), capacity, icu::UnicodeString::kInvariant) == CONST_STRING(7extractEiiPciNS0_10EInvariantE)(guest, start, length, guestBytes.data(), capacity, 0) && hostBytes == guestBytes);
        std::array<char16_t, 64> hostUnits{}, guestUnits{};
        UErrorCode hostStatus = U_ZERO_ERROR;
        std::int32_t guestStatus = 0;
        char16_t* const target = guestUnits.data();
        Require(host.extract(icu::Char16Ptr(hostUnits.data()), capacity, hostStatus) == CONST_STRING(7extractENS_9Char16PtrEiR10UErrorCode)(guest, &target, capacity, &guestStatus));
        Require(hostStatus == guestStatus && hostUnits == guestUnits);
        std::array<UChar32, 64> hostPoints{}, guestPoints{};
        hostStatus = U_ZERO_ERROR;
        guestStatus = 0;
        Require(host.toUTF32(hostPoints.data(), capacity, hostStatus) == CONST_STRING(7toUTF32EPiiR10UErrorCode)(guest, guestPoints.data(), capacity, &guestStatus));
        Require(hostStatus == guestStatus && hostPoints == guestPoints);
    }
    currentStep = -1;
    for (auto& guest : guests) STRING(D1Ev)(&guest);
}

struct Sink {
    const void* const* methods;
    std::string text;
    int flushes = 0;
    bool own = false;
    std::array<char, 4096> storage{};
};

void APS5_VABI SinkAppend(Sink* sink, const char* bytes, std::int32_t length) { sink->text.append(bytes, static_cast<std::size_t>(length)); }
char* APS5_VABI SinkBuffer(Sink* sink, std::int32_t, std::int32_t, char* scratch, std::int32_t scratchCapacity, std::int32_t* capacity) {
    *capacity = sink->own ? static_cast<std::int32_t>(sink->storage.size()) : scratchCapacity;
    return sink->own ? sink->storage.data() : scratch;
}
void APS5_VABI SinkFlush(Sink* sink) { ++sink->flushes; }

void CheckSinks() {
    const std::array<const void*, 5> methods{nullptr, nullptr, reinterpret_cast<const void*>(&SinkAppend), reinterpret_cast<const void*>(&SinkBuffer), reinterpret_cast<const void*>(&SinkFlush)};
    for (const std::size_t count : {0u, 5u, 400u, 3000u}) {
        const std::u16string text(count, u'\u20ac');
        Guest guest;
        STRING(C1EPKDsi)(&guest, text.data(), static_cast<std::int32_t>(count));
        for (const bool own : {false, true}) {
            Sink sink{methods.data(), {}, 0, own};
            CONST_STRING(6toUTF8ERNS_8ByteSinkE)(&guest, reinterpret_cast<Icu::LocaleByteSink*>(&sink));
            std::string expected;
            icu::UnicodeString(text.data(), static_cast<std::int32_t>(count)).toUTF8String(expected);
            Require(sink.text == expected && sink.flushes == (count == 0 ? 0 : 1));
        }
        STRING(D1Ev)(&guest);
    }
}

void CheckConstructors() {
    const auto check = [](const icu::UnicodeString& host, auto construct) {
        Guest guest;
        std::memset(&guest, 0xa5, sizeof(guest));
        construct(&guest);
        ++currentStep;
        Compare(host, guest);
        using GetLength = std::int32_t (APS5_VABI*)(const Guest*);
        using Destroy = void (APS5_VABI*)(Guest*);
        Require(reinterpret_cast<GetLength>(guest.methods[8])(&guest) == host.length());
        reinterpret_cast<Destroy>(guest.methods[0])(&guest);
    };
    check(icu::UnicodeString(), [](Guest* guest) { STRING(C2EDnii)(guest, nullptr, 3, 4); });
    check(icu::UnicodeString(u'\0'), [](Guest* guest) { STRING(C1EDs)(guest, u'\0'); });
    check(icu::UnicodeString(static_cast<UChar32>(0x1f600)), [](Guest* guest) { STRING(C2Ei)(guest, 0x1f600); });
    check(icu::UnicodeString(static_cast<UChar32>(-1)), [](Guest* guest) { STRING(C1Ei)(guest, -1); });
    const std::string longText(90, 'q');
    check(icu::UnicodeString::fromUTF8(longText), [&](Guest* guest) { STRING(C1EPKc)(guest, longText.c_str()); });
    check(icu::UnicodeString::fromUTF8(longText), [&](Guest* guest) { STRING(C2EPKci)(guest, longText.c_str(), -1); });
    check(icu::UnicodeString(longText.c_str(), -1, icu::UnicodeString::kInvariant), [&](Guest* guest) { STRING(C1EPKciNS0_10EInvariantE)(guest, longText.c_str(), -1, 0); });
    check(icu::UnicodeString::fromUTF8("\xe2\x82\xac\xff z"), [](Guest* guest) { STRING(8fromUTF8ENS_11StringPieceE)(guest, {"\xe2\x82\xac\xff z", 6}); });
    std::vector<UChar32> points(200, 0x1f600);
    points[3] = 0xd800;
    points[4] = 0x110000;
    for (const std::int32_t count : {0, 5, 27, 28, 200}) check(icu::UnicodeString::fromUTF32(points.data(), count), [&](Guest* guest) { STRING(9fromUTF32EPKii)(guest, points.data(), count); });
    char16_t hostBuffer[8]{u'a', u'b'}, guestBuffer[8]{u'a', u'b'};
    check(icu::UnicodeString(hostBuffer, -1, 8), [&](Guest* guest) { STRING(C1EPDsii)(guest, guestBuffer, -1, 8); });
    check(icu::UnicodeString(hostBuffer, 9, 8), [&](Guest* guest) { STRING(C1EPtii)(guest, reinterpret_cast<std::uint16_t*>(guestBuffer), 9, 8); });
    const char16_t* const text = u"alias";
    for (const auto& [terminated, length] : std::array<std::pair<bool, std::int32_t>, 6>{{{true, -1}, {true, 5}, {true, 4}, {false, 4}, {false, -1}, {true, -2}}}) {
        check(icu::UnicodeString(terminated, icu::ConstChar16Ptr(text), length), [&](Guest* guest) { STRING(C2EaNS_14ConstChar16PtrEi)(guest, terminated, &text, length); });
    }
}

void CheckStorage() {
    Guest first, second;
    STRING(C1Eiii)(&first, 100, u'x', 100);
    STRING(C1ERKS0_)(&second, &first);
    Require(first.heap.array == second.heap.array && CONST_STRING(8refCountEv)(&first) == 2);
    Require(CONST_STRING(16isBufferWritableEv)(&first) == 0 && CONST_STRING(10isWritableEv)(&first) == 1 && CONST_STRING(11hasMetaDataEv)(&first) == 0);
    STRING(6addRefEv)(&first);
    Require(STRING(9removeRefEv)(&first) == 2);
    std::int32_t* unused = nullptr;
    Require(STRING(18cloneArrayIfNeededEiiaPPia)(&second, 100, 100, 1, &unused, 0) == 1);
    Require(unused == nullptr && second.heap.array != first.heap.array && CONST_STRING(8refCountEv)(&first) == 1);
    auto* const before = second.heap.array;
    Require(STRING(18cloneArrayIfNeededEiiaPPia)(&second, 200, 200, 0, &unused, 1) == 1);
    Require(unused == reinterpret_cast<std::int32_t*>(before) - 1 && Length(second) == 0);
    uprv_free_nid_postfix(unused);
    failAllocations = true;
    Require(STRING(8doAppendERKS0_ii)(&second, &first, 0, MaxLength) == &second);
    STRING(7replaceEiiDs)(&first, 0, 0, u'y');
    Require(Length(first) == 101);
    Require(STRING(8allocateEi)(&second, 5000) == 0 && (second.stack.flags & 1) != 0);
    Guest letters, needle, replacement;
    STRING(C1EPKDs)(&letters, u"abcabcabcabcabcabcabcabc");
    STRING(C1EPKDs)(&needle, u"b");
    STRING(C1EPKDs)(&replacement, u"0123456789");
    STRING(14findAndReplaceERKS0_S2_)(&letters, &needle, &replacement);
    Require((letters.stack.flags & 1) != 0);
    failAllocations = false;
    std::int32_t index = 500;
    CONST_STRING(8pinIndexERi)(&first, &index);
    Require(index == 101 && CONST_STRING(8doEqualsERKS0_i)(&first, &first, 101) == 1);
    STRING(D1Ev)(&first);
}

void CheckThreads() {
    Guest shared;
    STRING(C1Eiii)(&shared, 100, u'x', 100);
    std::vector<std::thread> threads;
    for (int count = 0; count < 4; ++count) {
        threads.emplace_back([&] {
            for (int round = 0; round < 5000; ++round) {
                Guest copy;
                STRING(C1ERKS0_)(&copy, &shared);
                STRING(D1Ev)(&copy);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(CONST_STRING(8refCountEv)(&shared) == 1);
    STRING(D1Ev)(&shared);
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
    Guest guest;
    STRING(C1Ev)(&guest);
    RequireFault([] { STRING(C1Ev)(nullptr); });
    RequireFault([] { STRING(6appendEDs)(nullptr, u'a'); });
    RequireFault([&] { STRING(aSERKS0_)(&guest, nullptr); });
    RequireFault([&] { STRING(8doAppendEPKDsii)(&guest, reinterpret_cast<const char16_t*>(16), 0, 4); });
    RequireFault([&] { static_cast<void>(CONST_STRING(7compareENS_14ConstChar16PtrEi)(&guest, nullptr, 0)); });
    const std::array<const void*, 5> noMethods{};
    Sink sink{noMethods.data(), {}};
    STRING(6appendEDs)(&guest, u'a');
    RequireFault([&] { CONST_STRING(6toUTF8ERNS_8ByteSinkE)(&guest, reinterpret_cast<Icu::LocaleByteSink*>(&sink)); });
    guest.heap.array = nullptr;
    guest.stack.flags = static_cast<std::int16_t>((5 << 5) | 8);
    RequireFault([&] { static_cast<void>(CONST_STRING(10doHashCodeEv)(&guest)); });
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    for (std::uint32_t seed = 1; seed <= 12; ++seed) RandomOperations(seed, 400);
    CheckSinks();
    CheckConstructors();
    currentStep = -1;
    Require(liveBlocks == 0);
    CheckThreads();
    CheckStorage();
    CheckFaults();
    std::printf("ICU UnicodeString checks passed\n");
    return 0;
}
