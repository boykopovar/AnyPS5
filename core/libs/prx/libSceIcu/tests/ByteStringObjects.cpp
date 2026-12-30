#include "prx/libSceIcu/ByteStringObjects.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "bytesinkutil.h"
#include "charstr.h"
#include "cmemory.h"
#include "unicode/appendable.h"
#include "unicode/bytestream.h"
#include "unicode/edits.h"
#include "unicode/stringoptions.h"
#include "unicode/stringpiece.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

#define CHARSTRING(name) _ZN6icu_6810CharString##name##_nid_postfix
#define CONST_CHARSTRING(name) _ZNK6icu_6810CharString##name##_nid_postfix
#define ARRAY(name) _ZN6icu_6815MaybeStackArrayIcLi40EE##name##_nid_postfix
#define CONST_ARRAY(name) _ZNK6icu_6815MaybeStackArrayIcLi40EE##name##_nid_postfix
#define UTIL(name) _ZN6icu_6812ByteSinkUtil##name##_nid_postfix

namespace {

using Guest = Icu::CharString;

constexpr std::int32_t MaxLength = std::numeric_limits<std::int32_t>::max();
int currentStep = -1;
std::size_t liveBlocks = 0;
bool failAllocations = false;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU byte string check failed at line %u, step %d\n", location.line(), currentStep);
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

void Destroy(Guest* guest) { ARRAY(D1Ev)(reinterpret_cast<Icu::CharArray*>(guest)); }

std::int32_t Capacity(const icu::CharString& host) {
    std::int32_t capacity;
    std::memcpy(&capacity, reinterpret_cast<const char*>(&host) + 8, sizeof(capacity));
    return capacity;
}

void Compare(const icu::CharString& host, const Guest& guest, std::source_location location = std::source_location::current()) {
    Require(host.length() == guest.length && Capacity(host) == guest.capacity, location);
    Require((guest.data == guest.stackBuffer) == (guest.needToRelease == 0), location);
    Require(std::memcmp(host.data(), guest.data, static_cast<std::size_t>(guest.length) + 1) == 0, location);
    Require(CONST_CHARSTRING(4dataEv)(&guest) == guest.data && CONST_CHARSTRING(6lengthEv)(&guest) == guest.length, location);
}

std::string Text(std::mt19937& random, std::size_t longest) {
    std::string text(random() % (longest + 1), '\0');
    for (auto& byte : text) byte = "/ab\\\xe9 c."[random() % 8];
    return text;
}

void RandomOperations(std::uint32_t seed) {
    constexpr std::size_t Count = 3;
    std::mt19937 random(seed);
    std::array<icu::CharString, Count> hosts;
    std::array<Guest, Count> guests;
    std::memset(guests.data(), 0xa5, sizeof(guests));
    for (auto& guest : guests) CHARSTRING(C1Ev)(&guest);
    for (currentStep = 0; currentStep < 1500; ++currentStep) {
        const auto left = random() % Count, right = random() % Count;
        auto& host = hosts[left];
        auto* const guest = &guests[left];
        const auto text = Text(random, random() % 10 == 0 ? 300 : 20);
        const auto size = static_cast<std::int32_t>(text.size());
        const auto number = static_cast<std::int32_t>(random() % 90) - 5;
        UErrorCode hostStatus = random() % 25 == 0 ? U_PARSE_ERROR : U_ZERO_ERROR;
        std::int32_t status = hostStatus;
        const Icu::StringPiece piece{text.data(), size};
        Guest* returned = guest;
        switch (random() % 14) {
        case 0: host.append(text.data(), size, hostStatus); returned = CHARSTRING(6appendEPKciR10UErrorCode)(guest, text.data(), size, &status); break;
        case 1: host.append(text.c_str(), -1, hostStatus); returned = CHARSTRING(6appendEPKciR10UErrorCode)(guest, text.c_str(), -1, &status); break;
        case 2: host.append('x', hostStatus); returned = CHARSTRING(6appendEcR10UErrorCode)(guest, 'x', &status); break;
        case 3: host.append(hosts[right], hostStatus); returned = CHARSTRING(6appendERKS0_R10UErrorCode)(guest, &guests[right], &status); break;
        case 4: host.copyFrom(hosts[right], hostStatus); returned = CHARSTRING(8copyFromERKS0_R10UErrorCode)(guest, &guests[right], &status); break;
        case 5: host.truncate(number); returned = CHARSTRING(8truncateEi)(guest, number); break;
        case 6: {
            if (size > 0 && host.length() > 0 && host[host.length() - 1] != '/') host.append('/', hostStatus);
            host.append(text.data(), size, hostStatus);
            returned = CHARSTRING(14appendPathPartENS_11StringPieceER10UErrorCode)(guest, piece, &status);
            break;
        }
        case 7: {
            std::int32_t hostCapacity = -7, capacity = -7;
            const auto hint = static_cast<std::int32_t>(random() % 200);
            auto* const hostBuffer = host.getAppendBuffer(number, hint, hostCapacity, hostStatus);
            auto* const buffer = CHARSTRING(15getAppendBufferEiiRiR10UErrorCode)(guest, number, hint, &capacity, &status);
            Require(hostCapacity == capacity && (hostBuffer == nullptr) == (buffer == nullptr));
            const auto filled = (std::min)(capacity, 5);
            if (buffer == nullptr || filled <= 0) break;
            Require(buffer == guest->data + guest->length);
            std::memset(hostBuffer, 'z', static_cast<std::size_t>(filled));
            std::memset(buffer, 'z', static_cast<std::size_t>(filled));
            host.append(hostBuffer, filled, hostStatus);
            returned = CHARSTRING(6appendEPKciR10UErrorCode)(guest, buffer, filled, &status);
            break;
        }
        case 8: {
            std::u16string wide;
            for (const auto byte : text) wide.push_back(static_cast<unsigned char>(byte));
            host.appendInvariantChars(wide.data(), size, hostStatus);
            returned = CHARSTRING(20appendInvariantCharsEPKDsiR10UErrorCode)(guest, wide.data(), size, &status);
            break;
        }
        case 9: if (left != right) { host = std::move(hosts[right]); Guest moved; CHARSTRING(C1EOS0_)(&moved, &guests[right]); static_cast<void>(ARRAY(aSEOS1_)(reinterpret_cast<Icu::CharArray*>(guest), reinterpret_cast<Icu::CharArray*>(&moved))); guest->length = moved.length; Destroy(&moved); hosts[right].clear(); CHARSTRING(8truncateEi)(&guests[right], 0); guests[right].data[0] = 0; } break;
        case 10: { icu::CharString hostCopy(hosts[right], hostStatus); Guest copy; std::memset(&copy, 0x77, sizeof(copy)); CHARSTRING(C2ERKS0_R10UErrorCode)(&copy, &guests[right], &status); Compare(hostCopy, copy); Destroy(&copy); break; }
        case 11: if (random() % 4 == 0) { host.truncate(0); returned = CHARSTRING(8truncateEi)(guest, -3); } break;
        case 12: { const auto capacity = number + 40; const auto hint = static_cast<std::int32_t>(random() % 3) * 70; Guest grown; CHARSTRING(C1ERKS0_R10UErrorCode)(&grown, guest, &status); std::int32_t ok = 0; Require(CHARSTRING(14ensureCapacityEiiR10UErrorCode)(&grown, capacity, hint, &ok) == 1 && grown.capacity >= capacity && grown.length == (status > 0 ? 0 : guest->length)); Destroy(&grown); break; }
        default: { std::array<char, 64> hostBytes, bytes; hostBytes.fill('#'); bytes.fill('#'); const auto capacity = number > 64 ? 64 : number; Require(host.extract(hostBytes.data(), capacity, hostStatus) == CONST_CHARSTRING(7extractEPciR10UErrorCode)(guest, bytes.data(), capacity, &status) && hostBytes == bytes); break; }
        }
        Require(returned == guest && status == static_cast<std::int32_t>(hostStatus));
        for (std::size_t slot = 0; slot < Count; ++slot) Compare(hosts[slot], guests[slot]);
        Require(host.lastIndexOf('b') == CONST_CHARSTRING(11lastIndexOfEc)(guest, 'b'));
        const auto part = text.substr(0, 2);
        Require(host.contains(icu::StringPiece(part.data(), static_cast<std::int32_t>(part.size()))) == CONST_CHARSTRING(8containsENS_11StringPieceE)(guest, {part.data(), static_cast<std::int32_t>(part.size())}));
        std::int32_t cloneStatus = 0;
        auto* const clone = CONST_CHARSTRING(9cloneDataER10UErrorCode)(guest, &cloneStatus);
        Require(cloneStatus == 0 && std::strcmp(clone, guest->data) == 0);
        uprv_free_nid_postfix(clone);
        if (host.length() > 4000) {
            host.truncate(0);
            CHARSTRING(8truncateEi)(guest, 0);
        }
    }
    currentStep = -1;
    for (auto& guest : guests) Destroy(&guest);
}

void CheckPaths() {
    Guest guest;
    CHARSTRING(C2Ev)(&guest);
    std::int32_t status = 0;
    for (const auto* const part : {"dir", "sub/", "file"}) CHARSTRING(14appendPathPartENS_11StringPieceER10UErrorCode)(&guest, {part, static_cast<std::int32_t>(std::strlen(part))}, &status);
    Require(status == 0 && std::strcmp(guest.data, "dir/sub/file") == 0 && CONST_CHARSTRING(13getDirSepCharEv)(&guest) == '/');
    for (int count = 0; count < 2; ++count) CHARSTRING(27ensureEndsWithFileSeparatorER10UErrorCode)(&guest, &status);
    Require(std::strcmp(guest.data, "dir/sub/file/") == 0);
    CHARSTRING(6appendEPKciR10UErrorCode)(&guest, nullptr, 2, &status);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = 0;
    failAllocations = true;
    CHARSTRING(6appendEPKciR10UErrorCode)(&guest, std::string(200, 'q').c_str(), -1, &status);
    failAllocations = false;
    Require(status == U_MEMORY_ALLOCATION_ERROR && guest.length == 13 && guest.data == guest.stackBuffer);
}

void CheckArrays() {
    Icu::CharArray array, other;
    ARRAY(C1Ev)(&array);
    Require(array.data == array.stackBuffer && CONST_ARRAY(11getCapacityEv)(&array) == 40 && CONST_ARRAY(13getArrayLimitEv)(&array) == array.stackBuffer + 40);
    std::memcpy(array.stackBuffer, "stack", 6);
    ARRAY(C2EOS1_)(&other, &array);
    Require(other.data == other.stackBuffer && std::strcmp(other.data, "stack") == 0);
    Require(ARRAY(6resizeEii)(&other, 0, 6) == nullptr);
    Require(ARRAY(6resizeEii)(&other, 100, 6) == other.data && other.capacity == 100 && other.needToRelease == 1 && std::strcmp(CONST_ARRAY(8getAliasEv)(&other), "stack") == 0);
    Require(ARRAY(ixEl)(&other, 3) == other.data + 3 && CONST_ARRAY(ixEl)(&other, -1) == other.data - 1);
    std::int32_t status = 0;
    std::memset(other.data + 6, 'f', 94);
    ARRAY(8copyFromERKS1_R10UErrorCode)(&array, &other, &status);
    Require(status == 0 && array.capacity == 100 && array.data != other.data && std::memcmp(array.data, other.data, 100) == 0);
    auto* const moved = other.data;
    ARRAY(aSEOS1_)(&array, &other);
    Require(array.data == moved && other.data == other.stackBuffer && other.capacity == 40 && other.needToRelease == 0);
    std::int32_t capacity = 0;
    Require(ARRAY(13orphanOrCloneEiRi)(&array, 7, &capacity) == moved && capacity == 7 && array.data == array.stackBuffer);
    uprv_free_nid_postfix(moved);
    Require(ARRAY(13orphanOrCloneEiRi)(&array, 0, &capacity) == nullptr);
    auto* const clone = ARRAY(13orphanOrCloneEiRi)(&other, 500, &capacity);
    Require(capacity == 40 && std::memcmp(clone, "stack", 6) == 0);
    uprv_free_nid_postfix(clone);
    char buffer[8];
    ARRAY(12aliasInsteadEPci)(&array, buffer, 0);
    Require(array.data == array.stackBuffer);
    ARRAY(12aliasInsteadEPci)(&array, buffer, 8);
    Require(array.data == buffer && array.capacity == 8 && array.needToRelease == 0);
    ARRAY(17resetToStackArrayEv)(&array);
    Require(array.data == array.stackBuffer && array.capacity == 40);
    ARRAY(C1Ei10UErrorCode)(&other, 64, 0);
    Require(other.capacity == 64 && other.needToRelease == 1);
    ARRAY(12releaseArrayEv)(&other);
    ARRAY(C2Ei10UErrorCode)(&other, 64, 7);
    Require(other.capacity == 40);
}

template<typename Object>
void AppendThrough(Object* sink, const std::string& text) {
    using Append = void (APS5_VABI*)(void*, const char*, std::int32_t);
    reinterpret_cast<Append>(sink->methods[2])(sink, text.data(), static_cast<std::int32_t>(text.size()));
}

void CheckSinks(std::mt19937& random) {
    for (int round = 0; round < 200; ++round) {
        const auto capacity = static_cast<std::int32_t>(random() % 60) - 2;
        std::array<char, 64> hostBytes, bytes;
        hostBytes.fill('#');
        bytes.fill('#');
        icu::CheckedArrayByteSink host(hostBytes.data(), capacity);
        Icu::CheckedArrayByteSink sink;
        _ZN6icu_6820CheckedArrayByteSinkC1EPci_nid_postfix(&sink, bytes.data(), capacity);
        for (int step = 0; step < 6; ++step) {
            const auto text = Text(random, 20);
            const auto minimum = static_cast<std::int32_t>(random() % 12) - 1;
            char scratch[8];
            std::int32_t hostResult = -7, result = -7;
            const auto* const hostBuffer = host.GetAppendBuffer(minimum, 30, scratch, 8, &hostResult);
            const auto* const buffer = _ZN6icu_6820CheckedArrayByteSink15GetAppendBufferEiiPciPi_nid_postfix(&sink, minimum, 30, scratch, 8, &result);
            Require(hostResult == result && (hostBuffer == scratch) == (buffer == scratch) && (hostBuffer == nullptr) == (buffer == nullptr));
            host.Append(text.data(), static_cast<std::int32_t>(text.size()));
            AppendThrough(&sink, text);
            Require(hostBytes == bytes && host.NumberOfBytesWritten() == sink.size && (host.Overflowed() != 0) == (sink.overflowed != 0));
            Require(host.NumberOfBytesAppended() == _ZNK6icu_6820CheckedArrayByteSink21NumberOfBytesAppendedEv_nid_postfix(&sink));
        }
        _ZN6icu_6820CheckedArrayByteSink6AppendEPKci_nid_postfix(&sink, bytes.data(), MaxLength);
        host.Append(bytes.data(), sink.appended == MaxLength ? MaxLength : 0);
        Require(_ZN6icu_6820CheckedArrayByteSink5ResetEv_nid_postfix(&sink) == &sink && sink.size == 0 && sink.appended == 0 && sink.overflowed == 0);
    }

    Guest guest;
    CHARSTRING(C1Ev)(&guest);
    Icu::CharStringByteSink sink;
    _ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix(&sink, &guest);
    AppendThrough(&sink, "ab");
    char scratch[8];
    std::int32_t capacity = 0;
    Require(_ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix(&sink, 4, 10, scratch, 8, &capacity) == guest.data + 2 && capacity == 37);
    Require(_ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix(&sink, 0, 10, scratch, 8, &capacity) == nullptr && capacity == 0);
    failAllocations = true;
    Require(_ZN6icu_6818CharStringByteSink15GetAppendBufferEiiPciPi_nid_postfix(&sink, 100, 200, scratch, 100, &capacity) == scratch && capacity == 100);
    failAllocations = false;
    Require(std::strcmp(guest.data, "ab") == 0);

    Icu::ByteSink base;
    _ZN6icu_688ByteSinkC2Ev_nid_postfix(&base);
    Require(_ZN6icu_688ByteSink15GetAppendBufferEiiPciPi_nid_postfix(&base, 3, 9, scratch, 8, &capacity) == scratch && capacity == 8);
    _ZN6icu_688ByteSink5FlushEv_nid_postfix(&base);
    _ZN6icu_688ByteSinkD1Ev_nid_postfix(&base);
    auto* const heap = static_cast<Icu::CharStringByteSink*>(uprv_malloc_nid_postfix(sizeof(Icu::CharStringByteSink)));
    _ZN6icu_6818CharStringByteSinkC2EPNS_10CharStringE_nid_postfix(heap, &guest);
    _ZN6icu_6818CharStringByteSinkD0Ev_nid_postfix(heap);
}

void CheckUtilities(std::mt19937& random) {
    static constexpr std::array<char16_t, 8> Units{u'a', 0xe9, 0x20ac, 0xd83d, 0xde00, u'z', 0x7ff, 0x800};
    for (int round = 0; round < 200; ++round) {
        std::u16string change(random() % 150, u'\0');
        for (auto& unit : change) unit = Units[random() % Units.size()];
        change.push_back(u'e');
        const auto changeLength = static_cast<std::int32_t>(change.size()) - 1;
        const std::string text = Text(random, 30);
        const auto* const start = reinterpret_cast<const std::uint8_t*>(text.data());
        const auto* const limit = start + text.size();
        const auto options = random() % 2 == 0 ? static_cast<std::uint32_t>(U_OMIT_UNCHANGED_TEXT) : 0u;
        const auto point = static_cast<std::int32_t>(random() % 2 == 0 ? random() % 0x800 : 0x10000 + random() % 0x100000);
        std::string expected;
        icu::StringByteSink<std::string> hostSink(&expected);
        icu::Edits hostEdits;
        UErrorCode hostStatus = U_ZERO_ERROR;
        Guest guest;
        CHARSTRING(C1Ev)(&guest);
        Icu::CharStringByteSink stringSink;
        _ZN6icu_6818CharStringByteSinkC1EPNS_10CharStringE_nid_postfix(&stringSink, &guest);
        auto* const sink = reinterpret_cast<Icu::ByteSink*>(&stringSink);
        UEditsObject edits;
        std::memset(&edits, 0, sizeof(edits));
        edits.array = edits.stackArray;
        edits.capacity = 100;
        std::int32_t status = 0;
        Require(icu::ByteSinkUtil::appendChange(start, limit, change.data(), changeLength, hostSink, &hostEdits, hostStatus) == (UTIL(12appendChangeEPKhS2_PKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode)(start, limit, change.data(), changeLength, sink, &edits, &status) != 0));
        Require(icu::ByteSinkUtil::appendUnchanged(start, limit, hostSink, options, &hostEdits, hostStatus) == (UTIL(15appendUnchangedEPKhS2_RNS_8ByteSinkEjPNS_5EditsER10UErrorCode)(start, limit, sink, options, &edits, &status) != 0));
        icu::ByteSinkUtil::appendCodePoint(start, limit, point, hostSink, &hostEdits);
        UTIL(15appendCodePointEPKhS2_iRNS_8ByteSinkEPNS_5EditsE)(start, limit, point, sink, &edits);
        icu::ByteSinkUtil::appendCodePoint(3, point, hostSink);
        UTIL(15appendCodePointEiiRNS_8ByteSinkEPNS_5EditsE)(3, point, sink, nullptr);
        icu::ByteSinkUtil::appendTwoBytes(0x7e9, hostSink);
        UTIL(14appendTwoBytesEiRNS_8ByteSinkE)(0x7e9, sink);
        Require(hostStatus == status && std::string(guest.data, static_cast<std::size_t>(guest.length)) == expected);
        Require(hostEdits.lengthDelta() == edits.delta && hostEdits.numberOfChanges() == edits.numChanges);
        Destroy(&guest);
        status = U_PARSE_ERROR;
        Require(UTIL(12appendChangeEiPKDsiRNS_8ByteSinkEPNS_5EditsER10UErrorCode)(1, change.data(), changeLength, nullptr, nullptr, &status) == 0);
    }
}

void CheckPieces(std::mt19937& random) {
    for (int round = 0; round < 500; ++round) {
        const auto left = Text(random, 6), right = Text(random, 6);
        const auto start = static_cast<std::int32_t>(random() % 12) - 3, length = static_cast<std::int32_t>(random() % 12) - 3;
        const icu::StringPiece host(left.c_str()), hostTail(host, start), hostPart(host, start, length);
        Icu::StringPiece piece, tail, part;
        _ZN6icu_6811StringPieceC1EPKc_nid_postfix(&piece, left.c_str());
        _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(&tail, &piece, start);
        _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(&part, &piece, start, length);
        Require(piece.data == host.data() && piece.length == host.length());
        Require(tail.data == hostTail.data() && tail.length == hostTail.length() && part.data == hostPart.data() && part.length == hostPart.length());
        const Icu::StringPiece other{right.data(), static_cast<std::int32_t>(right.size())};
        Require(icu::StringPiece(host).compare(icu::StringPiece(right.data(), other.length)) == _ZN6icu_6811StringPiece7compareES0__nid_postfix(&piece, other));
        _ZN6icu_6811StringPiece3setEPKc_nid_postfix(&piece, nullptr);
        Require(piece.data == nullptr && piece.length == 0);
    }
}

struct Output {
    const void* const* methods;
    std::u16string text;
    std::size_t limit = 100;
};

std::int8_t APS5_VABI AppendUnit(Output* output, char16_t unit) {
    if (output->text.size() >= output->limit) return 0;
    output->text.push_back(unit);
    return 1;
}

void CheckAppendable() {
    const std::array<const void*, 4> methods{nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&AppendUnit)};
    Output output{methods.data(), {}};
    auto* const self = reinterpret_cast<Icu::GuestAppendable*>(&output);
    Require(_ZN6icu_6810Appendable15appendCodePointEi_nid_postfix(self, u'a') == 1 && _ZN6icu_6810Appendable15appendCodePointEi_nid_postfix(self, 0x1f600) == 1);
    Require(_ZN6icu_6810Appendable12appendStringEPKDsi_nid_postfix(self, u"bc\0d", 4) == 1 && _ZN6icu_6810Appendable12appendStringEPKDsi_nid_postfix(self, u"ef", -1) == 1);
    Require(output.text == std::u16string(u"a\U0001f600bc\0def", 9));
    output.limit = 10;
    Require(_ZN6icu_6810Appendable15appendCodePointEi_nid_postfix(self, 0x1f600) == 0 && output.text.size() == 10);
    Require(_ZN6icu_6810Appendable12appendStringEPKDsi_nid_postfix(self, u"x", -1) == 0 && _ZN6icu_6810Appendable21reserveAppendCapacityEi_nid_postfix(self, 5) == 1);
    char16_t scratch[4];
    std::int32_t capacity = -1;
    Require(_ZN6icu_6810Appendable15getAppendBufferEiiPDsiPi_nid_postfix(self, 4, 9, scratch, 4, &capacity) == scratch && capacity == 4);
    Require(_ZN6icu_6810Appendable15getAppendBufferEiiPDsiPi_nid_postfix(self, 5, 9, scratch, 4, &capacity) == nullptr && capacity == 0);
    _ZN6icu_6810AppendableD2Ev_nid_postfix(self);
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
    CHARSTRING(C1Ev)(&guest);
    std::int32_t status = 0;
    RequireFault([] { CHARSTRING(C1Ev)(nullptr); });
    RequireFault([&] { CHARSTRING(6appendEcR10UErrorCode)(&guest, 'a', nullptr); });
    RequireFault([&] { CHARSTRING(6appendEPKciR10UErrorCode)(&guest, reinterpret_cast<const char*>(16), 3, &status); });
    RequireFault([] { _ZN6icu_6811StringPieceC1EPKc_nid_postfix(nullptr, "a"); });
    const std::array<const void*, 4> noMethods{};
    Output output{noMethods.data(), {}};
    RequireFault([&] { static_cast<void>(_ZN6icu_6810Appendable15appendCodePointEi_nid_postfix(reinterpret_cast<Icu::GuestAppendable*>(&output), 'a')); });
    RequireFault([&] { UTIL(14appendTwoBytesEiRNS_8ByteSinkE)(0x80, reinterpret_cast<Icu::ByteSink*>(&output)); });
    guest.length = 60;
    RequireFault([&] { static_cast<void>(CONST_CHARSTRING(11lastIndexOfEc)(&guest, 'a')); });
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    std::mt19937 random(0x1231u);
    for (std::uint32_t seed = 1; seed <= 5; ++seed) RandomOperations(seed);
    CheckPaths();
    CheckArrays();
    CheckSinks(random);
    CheckUtilities(random);
    CheckPieces(random);
    CheckAppendable();
    Require(liveBlocks == 0);
    CheckFaults();
    std::printf("ICU byte string checks passed\n");
    return 0;
}
