#include "prx/libSceIcu/EditsObject.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <cstring>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU Edits check failed at line %u\n", location.line());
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

void EditsAccessors() {
    std::uint16_t heap[] = {0x1000, 0x2001, 0x7fff};
    Icu::EditsObject edits{};
    edits.array = edits.stackArray;
    Require(_ZNK6icu_685Edits10hasChangesEv_nid_postfix(&edits) == 0);
    Require(_ZNK6icu_685Edits8lastUnitEv_nid_postfix(&edits) == 0xffff);
    edits.numChanges = 256;
    Require(_ZNK6icu_685Edits10hasChangesEv_nid_postfix(&edits) == 1);
    edits.stackArray[0] = 0xfff;
    edits.length = 1;
    Require(_ZNK6icu_685Edits8lastUnitEv_nid_postfix(&edits) == 0xfff);
    edits.array = heap;
    edits.length = 3;
    Require(_ZNK6icu_685Edits8lastUnitEv_nid_postfix(&edits) == 0x7fff);
}

void IteratorAccessors() {
    Icu::EditsIteratorObject iterator;
    std::memset(&iterator, 0x55, sizeof(iterator));
    _ZN6icu_685Edits8IteratorC2Ev_nid_postfix(&iterator);
    Require(!iterator.array && iterator.index == 0 && iterator.length == 0 && iterator.remaining == 0);
    Require(iterator.onlyChanges == 0 && iterator.coarse == 0 && iterator.direction == 0 && iterator.changed == 0);
    Require(iterator.oldLength == 0 && iterator.newLength == 0 && iterator.sourceIndex == 0);
    Require(iterator.replacementIndex == 0 && iterator.destinationIndex == 0);
    iterator.changed = 1;
    iterator.oldLength = 11;
    iterator.newLength = 12;
    iterator.sourceIndex = 13;
    iterator.replacementIndex = 14;
    iterator.destinationIndex = 15;
    Require(_ZNK6icu_685Edits8Iterator9hasChangeEv_nid_postfix(&iterator) == 1);
    Require(_ZNK6icu_685Edits8Iterator9oldLengthEv_nid_postfix(&iterator) == 11);
    Require(_ZNK6icu_685Edits8Iterator9newLengthEv_nid_postfix(&iterator) == 12);
    Require(_ZNK6icu_685Edits8Iterator11sourceIndexEv_nid_postfix(&iterator) == 13);
    Require(_ZNK6icu_685Edits8Iterator16replacementIndexEv_nid_postfix(&iterator) == 14);
}

void Unreadable() {
    RequireRejected([] { _ZNK6icu_685Edits10hasChangesEv_nid_postfix(Unmapped<Icu::EditsObject>()); });
    Icu::EditsObject edits{};
    edits.array = Unmapped<std::uint16_t>();
    edits.length = 1;
    RequireRejected([&] { _ZNK6icu_685Edits8lastUnitEv_nid_postfix(&edits); });
    RequireRejected([] { _ZN6icu_685Edits8IteratorC2Ev_nid_postfix(Unmapped<Icu::EditsIteratorObject>()); });
    RequireRejected([] { _ZNK6icu_685Edits8Iterator9hasChangeEv_nid_postfix(Unmapped<Icu::EditsIteratorObject>()); });
}

}

int main() {
    EditsAccessors();
    IteratorAccessors();
    Unreadable();
}
