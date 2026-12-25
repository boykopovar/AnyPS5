#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/EditsObject.hpp"
#include "unicode/edits.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace {

constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBoundsError = 8;
constexpr std::int32_t MaxLength = std::numeric_limits<std::int32_t>::max();

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU Edits check failed at line %u\n", location.line());
    std::abort();
}

std::vector<void*> liveBlocks;
bool failAllocations = false;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
    void* block = std::malloc(size);
    liveBlocks.push_back(block);
    return block;
}

void* APS5_VABI Reallocate(const void*, void*, std::size_t) {
    std::abort();
}

void APS5_VABI Release(const void*, void* block) {
    const auto found = std::find(liveBlocks.begin(), liveBlocks.end(), block);
    if (found == liveBlocks.end()) std::abort();
    liveBlocks.erase(found);
    std::free(block);
}

struct GuestEdits : UEditsObject {
    GuestEdits() {
        std::memset(static_cast<UEditsObject*>(this), 0xa5, sizeof(UEditsObject));
        array = stackArray;
        capacity = 100;
        length = delta = numChanges = errorCode = 0;
    }
    ~GuestEdits() {
        _ZN6icu_685EditsD1Ev_nid_postfix(this);
    }
    GuestEdits(const GuestEdits&) = delete;
    GuestEdits& operator=(const GuestEdits&) = delete;

    void Unchanged(std::int32_t count) {
        _ZN6icu_685Edits12addUnchangedEi_nid_postfix(this, count);
    }
    void Replace(std::int32_t oldLength, std::int32_t newLength) {
        _ZN6icu_685Edits10addReplaceEii_nid_postfix(this, oldLength, newLength);
    }
    std::vector<std::uint16_t> Units() const {
        return {array, array + length};
    }
    UEditsIteratorObject Iterate(bool onlyChanges, bool coarse) const {
        UEditsIteratorObject iterator;
        std::memset(&iterator, 0xa5, sizeof(iterator));
        _ZN6icu_685Edits8IteratorC1EPKtiaa_nid_postfix(&iterator, array, length, onlyChanges, coarse);
        return iterator;
    }
};

struct Pair {
    GuestEdits guest;
    icu::Edits host;

    void Unchanged(std::int32_t count) {
        guest.Unchanged(count);
        host.addUnchanged(count);
    }
    void Replace(std::int32_t oldLength, std::int32_t newLength) {
        guest.Replace(oldLength, newLength);
        host.addReplace(oldLength, newLength);
    }
};

using HostIterator = icu::Edits::Iterator;

HostIterator HostIterate(const icu::Edits& edits, bool onlyChanges, bool coarse) {
    if (onlyChanges) return coarse ? edits.getCoarseChangesIterator() : edits.getFineChangesIterator();
    return coarse ? edits.getCoarseIterator() : edits.getFineIterator();
}

void RequireSame(const UEditsIteratorObject& guest, const HostIterator& host,
                 std::source_location location = std::source_location::current()) {
    Require((_ZNK6icu_685Edits8Iterator9hasChangeEv_nid_postfix(&guest) != 0) == static_cast<bool>(host.hasChange()), location);
    Require(_ZNK6icu_685Edits8Iterator9oldLengthEv_nid_postfix(&guest) == host.oldLength(), location);
    Require(_ZNK6icu_685Edits8Iterator9newLengthEv_nid_postfix(&guest) == host.newLength(), location);
    Require(_ZNK6icu_685Edits8Iterator11sourceIndexEv_nid_postfix(&guest) == host.sourceIndex(), location);
    Require(_ZNK6icu_685Edits8Iterator16replacementIndexEv_nid_postfix(&guest) == host.replacementIndex(), location);
    Require(guest.destIndex == host.destinationIndex(), location);
}

void RequireSameIteration(const GuestEdits& guest, const icu::Edits& host) {
    for (const bool onlyChanges : {false, true}) {
        for (const bool coarse : {false, true}) {
            auto guestIterator = guest.Iterate(onlyChanges, coarse);
            auto hostIterator = HostIterate(host, onlyChanges, coarse);
            for (;;) {
                std::int32_t guestStatus = 0;
                UErrorCode hostStatus = U_ZERO_ERROR;
                const bool more = _ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(&guestIterator, onlyChanges, &guestStatus) != 0;
                Require(more == static_cast<bool>(hostIterator.next(hostStatus)));
                Require(guestStatus == 0);
                RequireSame(guestIterator, hostIterator);
                if (!more) break;
            }
        }
    }
}

void RequireSame(const Pair& edits) {
    Require(edits.guest.delta == edits.host.lengthDelta());
    Require(edits.guest.numChanges == edits.host.numberOfChanges());
    Require((_ZNK6icu_685Edits10hasChangesEv_nid_postfix(&edits.guest) != 0) == static_cast<bool>(edits.host.hasChanges()));
    std::int32_t guestStatus = 0;
    UErrorCode hostStatus = U_ZERO_ERROR;
    Require((_ZNK6icu_685Edits11copyErrorToER10UErrorCode_nid_postfix(&edits.guest, &guestStatus) != 0) ==
            static_cast<bool>(edits.host.copyErrorTo(hostStatus)));
    Require(guestStatus == hostStatus);
    RequireSameIteration(edits.guest, edits.host);
}

struct Random {
    std::mt19937 engine{0x68u};

    std::int32_t Below(std::int32_t limit) {
        return static_cast<std::int32_t>(engine() % static_cast<std::uint32_t>(limit));
    }
    std::int32_t Length() {
        switch (Below(12)) {
        case 0: return 58 + Below(8);
        case 1: return 0x7ffe + Below(4);
        case 2: return 4090 + Below(12);
        default: return Below(9);
        }
    }
};

void Step(Pair& edits, Random& random) {
    if (random.Below(3) == 0) {
        edits.Unchanged(random.Length());
        return;
    }
    const std::int32_t oldLength = random.Length();
    const std::int32_t newLength = random.Length();
    for (std::int32_t repeat = random.Below(4) == 0 ? 1 + random.Below(6) : 1; repeat > 0; --repeat) edits.Replace(oldLength, newLength);
}

void Encoding() {
    GuestEdits edits;
    Require(_ZNK6icu_685Edits8lastUnitEv_nid_postfix(&edits) == 0xffff);
    edits.Unchanged(1);
    Require(edits.Units() == std::vector<std::uint16_t>{0});
    edits.Unchanged(0x1000);
    Require(edits.Units() == std::vector<std::uint16_t>{0x0fff, 0});
    for (std::int32_t count = 0; count < 513; ++count) edits.Replace(2, 1);
    Require(edits.Units() == std::vector<std::uint16_t>{0x0fff, 0, 0x23ff, 0x2200});
    Require(edits.numChanges == 513 && edits.delta == -513);
    _ZN6icu_685Edits5resetEv_nid_postfix(&edits);
    Require(edits.length == 0 && edits.delta == 0 && edits.numChanges == 0 && edits.errorCode == 0);
    edits.Replace(0, 1);
    edits.Replace(60, 60);
    edits.Replace(61, 7);
    edits.Replace(7, 0x7fff);
    edits.Replace(0x8000, 0x40000000);
    Require(edits.Units() == std::vector<std::uint16_t>{0x7001, 0x7f3c, 0x7f47, 0x803d, 0x71fd, 0xffff,
                                                       0x7fbf, 0x8001, 0x8000, 0x8000, 0x8000});
    _ZN6icu_685Edits6appendEi_nid_postfix(&edits, 0x12345);
    Require(_ZNK6icu_685Edits8lastUnitEv_nid_postfix(&edits) == 0x2345);
}

void Errors() {
    for (const auto& [oldLength, newLength] : std::initializer_list<std::array<std::int32_t, 2>>{{-1, 0}, {0, -1}, {-1, -1}}) {
        Pair edits;
        edits.Replace(3, 4);
        edits.Replace(oldLength, newLength);
        Require(edits.guest.errorCode == IllegalArgumentError);
        edits.Unchanged(5);
        edits.Replace(1, 1);
        RequireSame(edits);
    }
    Pair negative;
    negative.Unchanged(-1);
    Require(negative.guest.errorCode == IllegalArgumentError);
    RequireSame(negative);
    Pair growing;
    growing.Replace(0, MaxLength);
    growing.Replace(0, 1);
    Require(growing.guest.errorCode == IndexOutOfBoundsError && growing.guest.numChanges == 2);
    RequireSame(growing);
    Pair shrinking;
    shrinking.Replace(MaxLength, 0);
    shrinking.Replace(1, 0);
    Require(shrinking.guest.errorCode == 0);
    shrinking.Replace(1, 0);
    Require(shrinking.guest.errorCode == IndexOutOfBoundsError);
    std::int32_t status = 5;
    Require(_ZNK6icu_685Edits11copyErrorToER10UErrorCode_nid_postfix(&shrinking.guest, &status) == 1 && status == 5);
    auto iterator = shrinking.guest.Iterate(false, false);
    const auto before = iterator;
    Require(_ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(&iterator, 0, &status) == 0);
    Require(_ZN6icu_685Edits8Iterator8previousER10UErrorCode_nid_postfix(&iterator, &status) == 0);
    Require(_ZN6icu_685Edits8Iterator9findIndexEiaR10UErrorCode_nid_postfix(&iterator, 0, 1, &status) == -1);
    Require(_ZN6icu_685Edits8Iterator31destinationIndexFromSourceIndexEiR10UErrorCode_nid_postfix(&iterator, 1, &status) == 0);
    Require(status == 5 && std::memcmp(&iterator, &before, sizeof(before)) == 0);
}

void RandomSequences() {
    Random random;
    for (std::int32_t round = 0; round < 120; ++round) {
        Pair edits;
        for (std::int32_t steps = random.Below(60); steps > 0; --steps) Step(edits, random);
        RequireSame(edits);
        for (const bool coarse : {false, true}) {
            auto guestIterator = edits.guest.Iterate(false, coarse);
            auto hostIterator = HostIterate(edits.host, false, coarse);
            const std::int32_t range = random.Below(2) == 0 ? 120 : 40000;
            for (std::int32_t query = 0; query < 150; ++query) {
                const std::int32_t position = random.Below(range) - 2;
                std::int32_t guestStatus = 0;
                UErrorCode hostStatus = U_ZERO_ERROR;
                switch (random.Below(5)) {
                case 0:
                    Require((_ZN6icu_685Edits8Iterator15findSourceIndexEiR10UErrorCode_nid_postfix(&guestIterator, position, &guestStatus) != 0) ==
                            static_cast<bool>(hostIterator.findSourceIndex(position, hostStatus)));
                    break;
                case 1:
                    Require((_ZN6icu_685Edits8Iterator20findDestinationIndexEiR10UErrorCode_nid_postfix(&guestIterator, position, &guestStatus) != 0) ==
                            static_cast<bool>(hostIterator.findDestinationIndex(position, hostStatus)));
                    break;
                case 2:
                    Require(_ZN6icu_685Edits8Iterator31destinationIndexFromSourceIndexEiR10UErrorCode_nid_postfix(&guestIterator, position, &guestStatus) ==
                            hostIterator.destinationIndexFromSourceIndex(position, hostStatus));
                    break;
                case 3:
                    Require(_ZN6icu_685Edits8Iterator31sourceIndexFromDestinationIndexEiR10UErrorCode_nid_postfix(&guestIterator, position, &guestStatus) ==
                            hostIterator.sourceIndexFromDestinationIndex(position, hostStatus));
                    break;
                default:
                    Require((_ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(&guestIterator, 0, &guestStatus) != 0) ==
                            static_cast<bool>(hostIterator.next(hostStatus)));
                }
                RequireSame(guestIterator, hostIterator);
            }
        }
    }
}

void Backwards() {
    GuestEdits edits;
    edits.Unchanged(5000);
    for (std::int32_t count = 0; count < 3; ++count) edits.Replace(2, 1);
    edits.Replace(70, 40000);
    edits.Unchanged(3);
    edits.Replace(0, 100);
    std::int32_t status = 0;
    for (const bool coarse : {false, true}) {
        auto iterator = edits.Iterate(false, coarse);
        std::vector<std::array<std::int32_t, 6>> spans;
        const auto span = [&] {
            return std::array<std::int32_t, 6>{iterator.changed, iterator.oldLength, iterator.newLength,
                                              iterator.srcIndex, iterator.replIndex, iterator.destIndex};
        };
        while (_ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(&iterator, 0, &status)) spans.push_back(span());
        Require(spans.size() == (coarse ? 4u : 7u));
        for (; !spans.empty(); spans.pop_back()) {
            Require(_ZN6icu_685Edits8Iterator8previousER10UErrorCode_nid_postfix(&iterator, &status) == 1);
            Require(span() == spans.back());
        }
        Require(_ZN6icu_685Edits8Iterator8previousER10UErrorCode_nid_postfix(&iterator, &status) == 0);
        Require(iterator.index == 0 && iterator.dir == 0 && iterator.srcIndex == 0 && iterator.destIndex == 0);
    }
}

void IteratorParts() {
    UEditsIteratorObject iterator;
    for (const auto construct : {_ZN6icu_685Edits8IteratorC1Ev_nid_postfix, _ZN6icu_685Edits8IteratorC2Ev_nid_postfix}) {
        std::memset(&iterator, 0xa5, sizeof(iterator));
        construct(&iterator);
        Require(iterator.array == nullptr && iterator.length == 0 && iterator.onlyChanges == 0 && iterator.destIndex == 0);
        std::int32_t status = 0;
        Require(_ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(&iterator, 0, &status) == 0);
    }
    const std::uint16_t trails[] = {0x8123, 0x8001, 0x8002};
    _ZN6icu_685Edits8IteratorC2EPKtiaa_nid_postfix(&iterator, trails, 3, 1, 1);
    Require(iterator.onlyChanges == 1 && iterator.coarse == 1);
    Require(_ZN6icu_685Edits8Iterator10readLengthEi_nid_postfix(&iterator, 60) == 60 && iterator.index == 0);
    Require(_ZN6icu_685Edits8Iterator10readLengthEi_nid_postfix(&iterator, 61) == 0x123 && iterator.index == 1);
    Require(_ZN6icu_685Edits8Iterator10readLengthEi_nid_postfix(&iterator, 63) == 0x40008002 && iterator.index == 3);
    iterator.changed = 1;
    iterator.oldLength = 3;
    iterator.newLength = 5;
    _ZN6icu_685Edits8Iterator17updateNextIndexesEv_nid_postfix(&iterator);
    Require(iterator.srcIndex == 3 && iterator.replIndex == 5 && iterator.destIndex == 5);
    iterator.changed = 0;
    _ZN6icu_685Edits8Iterator21updatePreviousIndexesEv_nid_postfix(&iterator);
    Require(iterator.srcIndex == 0 && iterator.replIndex == 5 && iterator.destIndex == 0);
    iterator.changed = iterator.dir = 1;
    Require(_ZN6icu_685Edits8Iterator6noNextEv_nid_postfix(&iterator) == 0);
    Require(iterator.changed == 0 && iterator.dir == 0 && iterator.oldLength == 0 && iterator.newLength == 0);
}

void Merging() {
    Random random;
    std::int32_t merged = 0;
    for (std::int32_t round = 0; round < 250; ++round) {
        Pair ab;
        Pair bc;
        Pair ac;
        if (random.Below(2) == 0) ac.Replace(2, 3);
        for (std::int32_t steps = random.Below(25); steps > 0; --steps) Step(ab, random);
        std::int32_t middle = 0;
        {
            UErrorCode status = U_ZERO_ERROR;
            auto iterator = ab.host.getFineIterator();
            while (iterator.next(status)) middle += iterator.newLength();
        }
        while (middle > 0) {
            const std::int32_t used = (std::min)(middle, random.Length());
            if (random.Below(2) == 0) {
                bc.Unchanged(used);
            } else {
                bc.Replace(used, random.Length());
            }
            middle -= used;
        }
        if (random.Below(8) == 0) bc.Unchanged(1 + random.Below(3));
        if (random.Below(8) == 0) ab.Replace(1, 1 + random.Below(3));
        std::int32_t guestStatus = 0;
        UErrorCode hostStatus = U_ZERO_ERROR;
        Require(_ZN6icu_685Edits14mergeAndAppendERKS0_S2_R10UErrorCode_nid_postfix(&ac.guest, &ab.guest, &bc.guest, &guestStatus) == &ac.guest);
        ac.host.mergeAndAppend(ab.host, bc.host, hostStatus);
        Require(guestStatus == hostStatus);
        merged += guestStatus == 0;
        RequireSame(ac);
    }
    Require(merged > 100 && merged < 250);
    GuestEdits failed;
    failed.Unchanged(-1);
    GuestEdits empty;
    std::int32_t status = 0;
    _ZN6icu_685Edits14mergeAndAppendERKS0_S2_R10UErrorCode_nid_postfix(&failed, &empty, &empty, &status);
    Require(status == IllegalArgumentError);
    status = 5;
    _ZN6icu_685Edits14mergeAndAppendERKS0_S2_R10UErrorCode_nid_postfix(&empty, &failed, &failed, &status);
    Require(status == 5 && empty.length == 0);
}

void Fill(GuestEdits& edits, std::int32_t units) {
    while (edits.length < units) {
        edits.Replace(1, 2);
        edits.Unchanged(1);
    }
}

void Storage() {
    GuestEdits large;
    Fill(large, 100);
    Require(large.array == large.stackArray && liveBlocks.empty());
    Fill(large, 2000);
    Require(large.capacity == 2000 && liveBlocks.size() == 1);
    Fill(large, 2002);
    Require(large.capacity == 4000 && liveBlocks.size() == 1 && large.array == liveBlocks[0]);
    const auto units = large.Units();

    GuestEdits copy;
    Require(_ZN6icu_685EditsaSERKS0__nid_postfix(&copy, &large) == &copy);
    Require(copy.Units() == units && copy.capacity == 2002 && copy.delta == large.delta && copy.numChanges == large.numChanges);
    Require(_ZN6icu_685EditsaSERKS0__nid_postfix(&copy, &copy) == &copy && copy.Units() == units);

    GuestEdits moved;
    auto* const block = large.array;
    Require(_ZN6icu_685EditsaSEOS0__nid_postfix(&moved, &large) == &moved);
    Require(moved.array == block && moved.capacity == 4000 && moved.Units() == units);
    Require(large.array == large.stackArray && large.capacity == 100 && large.length == 0 && large.numChanges == 0);

    _ZN6icu_685Edits5resetEv_nid_postfix(&moved);
    Fill(moved, 10);
    Require(moved.array == block);
    const auto few = moved.Units();
    _ZN6icu_685EditsaSEOS0__nid_postfix(&copy, &moved);
    Require(copy.array == copy.stackArray && copy.capacity == 100 && copy.Units() == few);
    Require(moved.array == block && moved.Units() == few);

    _ZN6icu_685Edits9growArrayEv_nid_postfix(&copy);
    Require(copy.capacity == 2000 && copy.Units() == few);
    Fill(copy, 150);
    _ZN6icu_685EditsaSEOS0__nid_postfix(&copy, &copy);
    Require(copy.array == copy.stackArray && copy.length == 0 && liveBlocks.size() == 1);

    GuestEdits constructed;
    constructed.length = moved.length;
    _ZN6icu_685Edits9copyArrayERKS0__nid_postfix(&constructed, &moved);
    Require(constructed.Units() == few);
    GuestEdits taken;
    taken.length = moved.length;
    _ZN6icu_685Edits9moveArrayERS0__nid_postfix(&taken, &moved);
    Require(taken.Units() == few);
    _ZN6icu_685Edits12releaseArrayEv_nid_postfix(&moved);
    Require(liveBlocks.empty());
    moved.array = moved.stackArray;
    moved.length = 0;

    GuestEdits failed;
    failed.Replace(1, 2);
    failed.Unchanged(-1);
    Fill(taken, 10);
    _ZN6icu_685EditsaSERKS0__nid_postfix(&taken, &failed);
    Require(taken.errorCode == IllegalArgumentError && taken.length == 0 && taken.numChanges == 0);
    _ZN6icu_685EditsaSEOS0__nid_postfix(&constructed, &failed);
    Require(constructed.errorCode == IllegalArgumentError && constructed.length == 0 && failed.length == 1);
}

void AllocationFailure() {
    GuestEdits edits;
    Fill(edits, 100);
    failAllocations = true;
    edits.Replace(5, 1);
    failAllocations = false;
    Require(edits.errorCode == MemoryAllocationError && edits.length == 100 && edits.array == edits.stackArray);

    GuestEdits change;
    Fill(change, 96);
    failAllocations = true;
    change.Replace(61, 1);
    failAllocations = false;
    Require(change.errorCode == MemoryAllocationError && change.length == 96);

    GuestEdits source;
    Fill(source, 200);
    GuestEdits copy;
    copy.Replace(1, 1);
    failAllocations = true;
    _ZN6icu_685EditsaSERKS0__nid_postfix(&copy, &source);
    failAllocations = false;
    Require(copy.errorCode == MemoryAllocationError && copy.length == 0 && copy.delta == 0 && copy.numChanges == 0);

    GuestEdits full;
    std::uint16_t* const stack = full.array;
    std::uint16_t block[1]{};
    full.array = block;
    full.capacity = MaxLength;
    Require(_ZN6icu_685Edits9growArrayEv_nid_postfix(&full) == 0 && full.errorCode == IndexOutOfBoundsError);
    full.capacity = 4;
    full.errorCode = 0;
    Require(_ZN6icu_685Edits9growArrayEv_nid_postfix(&full) == 0 && full.errorCode == IndexOutOfBoundsError);
    full.array = stack;
}

template<typename TCall>
void RequireFault(TCall call, std::source_location location = std::source_location::current()) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, location);
}

void Faults() {
    GuestEdits edits;
    auto iterator = edits.Iterate(false, false);
    std::int32_t status = 0;
    RequireFault([] { _ZN6icu_685Edits12addUnchangedEi_nid_postfix(nullptr, 1); });
    RequireFault([] { _ZN6icu_685EditsD2Ev_nid_postfix(nullptr); });
    RequireFault([&] { _ZN6icu_685EditsaSERKS0__nid_postfix(&edits, nullptr); });
    RequireFault([&] { _ZNK6icu_685Edits11copyErrorToER10UErrorCode_nid_postfix(&edits, nullptr); });
    RequireFault([&] { _ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(&iterator, 0, nullptr); });
    RequireFault([&] { _ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(nullptr, 0, &status); });
    _ZN6icu_685Edits8IteratorC1EPKtiaa_nid_postfix(&iterator, nullptr, 1, 0, 0);
    RequireFault([&] { _ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(&iterator, 0, &status); });
}

}

int main() {
    std::int32_t status = 0;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == 0);
    Encoding();
    Errors();
    RandomSequences();
    Backwards();
    IteratorParts();
    Merging();
    Storage();
    AllocationFailure();
    Faults();
    Require(liveBlocks.empty());
    u_cleanup_nid_postfix();
    return 0;
}
