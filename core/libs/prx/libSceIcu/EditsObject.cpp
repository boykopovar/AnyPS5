// Derived from icu4c/source/common/edits.cpp and icu4c/source/common/unicode/edits.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/edits.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/edits.h
//
// The notice of edits.cpp, verbatim:
//   © 2017 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//
// The notice of edits.h, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html

#include "prx/libSceIcu/EditsObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <type_traits>
#include <type_traits>
#include <type_traits>

static_assert(offsetof(UEditsObject, array) == 0);
static_assert(offsetof(UEditsObject, capacity) == 8);
static_assert(offsetof(UEditsObject, length) == 12);
static_assert(offsetof(UEditsObject, delta) == 16);
static_assert(offsetof(UEditsObject, numChanges) == 20);
static_assert(offsetof(UEditsObject, errorCode) == 24);
static_assert(offsetof(UEditsObject, stackArray) == 28);
static_assert(sizeof(UEditsObject) == 232);
static_assert(offsetof(UEditsIteratorObject, array) == 0);
static_assert(offsetof(UEditsIteratorObject, index) == 8);
static_assert(offsetof(UEditsIteratorObject, length) == 12);
static_assert(offsetof(UEditsIteratorObject, remaining) == 16);
static_assert(offsetof(UEditsIteratorObject, onlyChanges) == 20);
static_assert(offsetof(UEditsIteratorObject, coarse) == 21);
static_assert(offsetof(UEditsIteratorObject, dir) == 22);
static_assert(offsetof(UEditsIteratorObject, changed) == 23);
static_assert(offsetof(UEditsIteratorObject, oldLength) == 24);
static_assert(offsetof(UEditsIteratorObject, newLength) == 28);
static_assert(offsetof(UEditsIteratorObject, srcIndex) == 32);
static_assert(offsetof(UEditsIteratorObject, replIndex) == 36);
static_assert(offsetof(UEditsIteratorObject, destIndex) == 40);
static_assert(sizeof(UEditsIteratorObject) == 48);

namespace {

constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBoundsError = 8;

constexpr std::int32_t MaxUnchangedLength = 0x1000;
constexpr std::int32_t MaxUnchanged = MaxUnchangedLength - 1;
constexpr std::int32_t MaxShortOldLength = 6;
constexpr std::int32_t MaxShortNewLength = 7;
constexpr std::int32_t ShortCountMask = 0x1ff;
constexpr std::int32_t MaxShortChange = 0x6fff;
constexpr std::int32_t LongChange = 0x7000;
constexpr std::int32_t OneTrail = 61;
constexpr std::int32_t TwoTrails = 62;
constexpr std::int32_t TrailBit = 0x8000;
constexpr std::int32_t TrailMask = 0x7fff;
constexpr std::int32_t MaxRecordUnits = 5;
constexpr std::int32_t StackCapacity = static_cast<std::int32_t>(std::extent_v<decltype(UEditsObject::stackArray)>);
constexpr std::size_t IteratorBytes = offsetof(UEditsIteratorObject, destIndex) + sizeof(UEditsIteratorObject::destIndex);
constexpr std::int32_t FirstHeapCapacity = 2000;
constexpr std::int32_t MaxLength = (std::numeric_limits<std::int32_t>::max)();
constexpr std::int32_t MinLength = (std::numeric_limits<std::int32_t>::min)();

void Load(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
}

void Store(void* destination, const void* source, std::size_t bytes, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
}

std::int32_t LoadStatus(const std::int32_t* status, const char* function) {
    std::int32_t value = 0;
    Load(&value, status, sizeof(value), function);
    return value;
}

std::int32_t Sum(std::int32_t left, std::int32_t right) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) + static_cast<std::uint32_t>(right));
}

std::int32_t Difference(std::int32_t left, std::int32_t right) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) - static_cast<std::uint32_t>(right));
}

std::int32_t Product(std::int32_t left, std::int32_t right) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(left) * static_cast<std::uint32_t>(right));
}

std::int32_t ShortCount(std::int32_t unit) {
    return (unit & ShortCountMask) + 1;
}

std::int32_t ShortOldLength(std::int32_t unit) {
    return unit >> 12;
}

std::int32_t ShortNewLength(std::int32_t unit) {
    return (unit >> 9) & MaxShortNewLength;
}

void CopyUnits(std::uint16_t* destination, const std::uint16_t* source, std::int32_t count, const char* function) {
    if (destination == source) return;
    std::uint16_t chunk[256];
    for (std::int32_t done = 0; done < count;) {
        const std::int32_t units = (std::min)(count - done, static_cast<std::int32_t>(std::size(chunk)));
        Load(chunk, source + done, static_cast<std::size_t>(units) * sizeof(*chunk), function);
        Store(destination + done, chunk, static_cast<std::size_t>(units) * sizeof(*chunk), function);
        done += units;
    }
}

struct Fields {
    std::uint16_t* array;
    std::int32_t capacity;
    std::int32_t length;
    std::int32_t delta;
    std::int32_t numChanges;
    std::int32_t errorCode;
};

constexpr std::size_t FieldBytes = offsetof(UEditsObject, stackArray);
static_assert(offsetof(Fields, errorCode) + sizeof(Fields::errorCode) == FieldBytes);

Fields LoadFields(const UEditsObject* object, const char* function) {
    Fields fields{};
    Load(&fields, object, FieldBytes, function);
    return fields;
}

class Edits {
public:
    Edits(UEditsObject* self, const char* caller) : object(self), function(caller), fields(LoadFields(self, caller)), loaded(fields) {}

    void Commit() const {
        if (std::memcmp(&fields, &loaded, FieldBytes) != 0) Store(object, &fields, FieldBytes, function);
    }

    std::int32_t Error() const {
        return fields.errorCode;
    }

    void Clear() {
        fields.length = fields.delta = fields.numChanges = 0;
    }

    void Reset() {
        Clear();
        fields.errorCode = 0;
    }

    void Assign(const Fields& other) {
        fields.length = other.length;
        fields.delta = other.delta;
        fields.numChanges = other.numChanges;
        fields.errorCode = other.errorCode;
    }

    void Release() const {
        if (fields.array != stackArray()) uprv_free_nid_postfix(fields.array);
    }

    void CopyArray(const std::uint16_t* source) {
        if (fields.errorCode > 0) {
            Clear();
            return;
        }
        if (fields.length > fields.capacity) {
            std::uint16_t* replacement = allocate(fields.length);
            if (!replacement) {
                Clear();
                fields.errorCode = MemoryAllocationError;
                return;
            }
            Release();
            fields.array = replacement;
            fields.capacity = fields.length;
        }
        CopyUnits(fields.array, source, fields.length, function);
    }

    void MoveArray(UEditsObject* source, const Fields& from) {
        if (fields.errorCode > 0) {
            Clear();
            Commit();
            return;
        }
        Release();
        if (fields.length > StackCapacity) {
            fields.array = from.array;
            fields.capacity = from.capacity;
            Commit();
            const Fields emptied{stackArrayOf(source), StackCapacity, 0, 0, 0, 0};
            Store(source, &emptied, FieldBytes, function);
            return;
        }
        fields.array = stackArray();
        fields.capacity = StackCapacity;
        CopyUnits(fields.array, source == object ? fields.array : from.array, fields.length, function);
        Commit();
    }

    std::int32_t LastUnit() const {
        if (fields.length <= 0) return 0xffff;
        std::uint16_t unit = 0;
        Load(&unit, fields.array + fields.length - 1, sizeof(unit), function);
        return unit;
    }

    void Append(std::int32_t unit) {
        if (fields.length < fields.capacity || Grow()) storeUnit(fields.length++, unit);
    }

    bool Grow() {
        std::int32_t capacity = 0;
        if (fields.array == stackArray()) {
            capacity = FirstHeapCapacity;
        } else if (fields.capacity == MaxLength) {
            fields.errorCode = IndexOutOfBoundsError;
            return false;
        } else if (fields.capacity >= MaxLength / 2) {
            capacity = MaxLength;
        } else {
            capacity = Product(2, fields.capacity);
        }
        if (Difference(capacity, fields.capacity) < MaxRecordUnits) {
            fields.errorCode = IndexOutOfBoundsError;
            return false;
        }
        std::uint16_t* replacement = allocate(capacity);
        if (!replacement) {
            fields.errorCode = MemoryAllocationError;
            return false;
        }
        CopyUnits(replacement, fields.array, fields.length, function);
        Release();
        fields.array = replacement;
        fields.capacity = capacity;
        return true;
    }

    void AddUnchanged(std::int32_t unchangedLength) {
        if (fields.errorCode > 0 || unchangedLength == 0) return;
        if (unchangedLength < 0) {
            fields.errorCode = IllegalArgumentError;
            return;
        }
        const std::int32_t last = LastUnit();
        if (last < MaxUnchanged) {
            const std::int32_t room = MaxUnchanged - last;
            if (room >= unchangedLength) {
                storeUnit(fields.length - 1, last + unchangedLength);
                return;
            }
            storeUnit(fields.length - 1, MaxUnchanged);
            unchangedLength -= room;
        }
        for (; unchangedLength >= MaxUnchangedLength; unchangedLength -= MaxUnchangedLength) Append(MaxUnchanged);
        if (unchangedLength > 0) Append(unchangedLength - 1);
    }

    void AddReplace(std::int32_t oldLength, std::int32_t newLength) {
        if (fields.errorCode > 0) return;
        if (oldLength < 0 || newLength < 0) {
            fields.errorCode = IllegalArgumentError;
            return;
        }
        if (oldLength == 0 && newLength == 0) return;
        fields.numChanges = Sum(fields.numChanges, 1);
        const std::int64_t total = std::int64_t{fields.delta} + newLength - oldLength;
        if (total > MaxLength || total < MinLength) {
            fields.errorCode = IndexOutOfBoundsError;
            return;
        }
        fields.delta = static_cast<std::int32_t>(total);
        if (oldLength > 0 && oldLength <= MaxShortOldLength && newLength <= MaxShortNewLength) {
            addShortChange((oldLength << 12) | (newLength << 9));
        } else {
            addLongChange(oldLength, newLength);
        }
    }

private:
    static std::uint16_t* stackArrayOf(UEditsObject* owner) {
        return reinterpret_cast<std::uint16_t*>(reinterpret_cast<std::uintptr_t>(owner) + FieldBytes);
    }

    static std::uint16_t* allocate(std::int32_t units) {
        return static_cast<std::uint16_t*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(units) * sizeof(std::uint16_t)));
    }

    std::uint16_t* stackArray() const {
        return stackArrayOf(object);
    }

    void storeUnit(std::int32_t position, std::int32_t value) const {
        const auto unit = static_cast<std::uint16_t>(value);
        Store(fields.array + position, &unit, sizeof(unit), function);
    }

    void addShortChange(std::int32_t record) {
        const std::int32_t last = LastUnit();
        if (last > MaxUnchanged && last < MaxShortChange && (last & ~ShortCountMask) == record &&
            (last & ShortCountMask) < ShortCountMask) {
            storeUnit(fields.length - 1, last + 1);
            return;
        }
        Append(record);
    }

    void addLongChange(std::int32_t oldLength, std::int32_t newLength) {
        std::uint16_t record[MaxRecordUnits];
        std::int32_t units = 1;
        const auto encode = [&](std::int32_t length) {
            if (length < OneTrail) return length;
            if (length <= TrailMask) {
                record[units++] = static_cast<std::uint16_t>(TrailBit | length);
                return OneTrail;
            }
            record[units++] = static_cast<std::uint16_t>(TrailBit | (length >> 15));
            record[units++] = static_cast<std::uint16_t>(TrailBit | length);
            return TwoTrails + (length >> 30);
        };
        const std::int32_t oldField = encode(oldLength);
        const std::int32_t newField = encode(newLength);
        record[0] = static_cast<std::uint16_t>(LongChange | (oldField << 6) | newField);
        if (units == 1) {
            Append(record[0]);
            return;
        }
        if (Difference(fields.capacity, fields.length) < MaxRecordUnits && !Grow()) return;
        Store(fields.array + fields.length, record, static_cast<std::size_t>(units) * sizeof(*record), function);
        fields.length += units;
    }

    UEditsObject* object;
    const char* function;
    Fields fields;
    const Fields loaded;
};

class Iterator {
public:
    Iterator(const UEditsIteratorObject& initial, const char* caller) : state(initial), function(caller) {}

    static Iterator Fine(const Fields& edits, const char* caller) {
        UEditsIteratorObject initial{};
        initial.array = edits.array;
        initial.length = edits.length;
        return Iterator(initial, caller);
    }

    const UEditsIteratorObject& State() const {
        return state;
    }

    std::int32_t ReadLength(std::int32_t head) {
        if (head < OneTrail) return head;
        if (head < TwoTrails) return unitAt(state.index++) & TrailMask;
        const std::int32_t high = unitAt(state.index) & TrailMask;
        const std::int32_t low = unitAt(state.index + 1) & TrailMask;
        state.index += 2;
        return ((head & 1) << 30) | (high << 15) | low;
    }

    void UpdateNextIndexes() {
        advance(1);
    }

    void UpdatePreviousIndexes() {
        advance(-1);
    }

    bool NoNext() {
        state.dir = 0;
        state.changed = 0;
        state.oldLength = state.newLength = 0;
        return false;
    }

    bool Next(bool onlyChanges) {
        if (state.dir > 0) {
            UpdateNextIndexes();
        } else {
            const bool turning = state.dir < 0 && state.remaining > 0;
            state.dir = 1;
            if (turning) {
                ++state.index;
                return true;
            }
        }
        if (state.remaining > 1) {
            --state.remaining;
            return true;
        }
        if (state.remaining == 1) state.remaining = 0;
        if (state.index >= state.length) return NoNext();
        std::int32_t unit = unitAt(state.index++);
        if (unit <= MaxUnchanged) {
            state.changed = 0;
            state.oldLength = unit + 1;
            while (state.index < state.length && (unit = unitAt(state.index)) <= MaxUnchanged) {
                ++state.index;
                state.oldLength = Sum(state.oldLength, unit + 1);
            }
            state.newLength = state.oldLength;
            if (!onlyChanges) return true;
            UpdateNextIndexes();
            if (state.index >= state.length) return NoNext();
            ++state.index;
        }
        state.changed = 1;
        if (unit <= MaxShortChange) {
            if (beginShortChange(unit)) {
                if (ShortCount(unit) > 1) state.remaining = ShortCount(unit);
                return true;
            }
        } else {
            state.oldLength = ReadLength((unit >> 6) & 0x3f);
            state.newLength = ReadLength(unit & 0x3f);
            if (!state.coarse) return true;
        }
        while (state.index < state.length && (unit = unitAt(state.index)) > MaxUnchanged) {
            ++state.index;
            if (unit <= MaxShortChange) {
                addShortChange(unit);
            } else {
                addLongChange(unit);
            }
        }
        return true;
    }

    bool Previous() {
        if (state.dir >= 0) {
            if (state.dir > 0) {
                if (state.remaining > 0) {
                    --state.index;
                    state.dir = -1;
                    return true;
                }
                UpdateNextIndexes();
            }
            state.dir = -1;
        }
        if (state.remaining > 0) {
            if (state.remaining <= (unitAt(state.index) & ShortCountMask)) {
                ++state.remaining;
                UpdatePreviousIndexes();
                return true;
            }
            state.remaining = 0;
        }
        if (state.index <= 0) return NoNext();
        std::int32_t unit = unitAt(--state.index);
        if (unit <= MaxUnchanged) {
            state.changed = 0;
            state.oldLength = unit + 1;
            while (state.index > 0 && (unit = unitAt(state.index - 1)) <= MaxUnchanged) {
                --state.index;
                state.oldLength = Sum(state.oldLength, unit + 1);
            }
            state.newLength = state.oldLength;
            UpdatePreviousIndexes();
            return true;
        }
        state.changed = 1;
        if (unit <= MaxShortChange) {
            if (beginShortChange(unit)) {
                if (ShortCount(unit) > 1) state.remaining = 1;
                UpdatePreviousIndexes();
                return true;
            }
        } else {
            if (unit <= TrailMask) {
                state.oldLength = ReadLength((unit >> 6) & 0x3f);
                state.newLength = ReadLength(unit & 0x3f);
            } else {
                while ((unit = unitAt(--state.index)) > TrailMask) {}
                const std::int32_t head = state.index++;
                state.oldLength = ReadLength((unit >> 6) & 0x3f);
                state.newLength = ReadLength(unit & 0x3f);
                state.index = head;
            }
            if (!state.coarse) {
                UpdatePreviousIndexes();
                return true;
            }
        }
        while (state.index > 0 && (unit = unitAt(state.index - 1)) > MaxUnchanged) {
            --state.index;
            if (unit <= MaxShortChange) {
                addShortChange(unit);
            } else if (unit <= TrailMask) {
                const std::int32_t head = state.index++;
                addLongChange(unit);
                state.index = head;
            }
        }
        UpdatePreviousIndexes();
        return true;
    }

    std::int32_t FindIndex(std::int32_t position, bool findSource) {
        if (position < 0) return -1;
        const std::int32_t& start = findSource ? state.srcIndex : state.destIndex;
        const std::int32_t& span = findSource ? state.oldLength : state.newLength;
        if (position < start) {
            if (position >= start / 2) {
                for (;;) {
                    Previous();
                    if (position >= start) return 0;
                    if (state.remaining > 0) {
                        const std::int32_t count = ShortCount(unitAt(state.index)) - state.remaining;
                        if (position >= Difference(start, Product(count, span))) {
                            const std::int32_t steps = (start - position - 1) / span + 1;
                            advance(-steps);
                            state.remaining += steps;
                            return 0;
                        }
                        advance(-count);
                        state.remaining = 0;
                    }
                }
            }
            state.dir = 0;
            state.index = state.remaining = state.oldLength = state.newLength = 0;
            state.srcIndex = state.replIndex = state.destIndex = 0;
        } else if (position < Sum(start, span)) {
            return 0;
        }
        while (Next(false)) {
            if (position < Sum(start, span)) return 0;
            if (state.remaining > 1) {
                if (position < Sum(start, Product(state.remaining, span))) {
                    const std::int32_t steps = (position - start) / span;
                    advance(steps);
                    state.remaining -= steps;
                    return 0;
                }
                state.oldLength = Product(state.oldLength, state.remaining);
                state.newLength = Product(state.newLength, state.remaining);
                state.remaining = 0;
            }
        }
        return 1;
    }

    std::int32_t MapIndex(std::int32_t position, bool fromSource) {
        const std::int32_t where = FindIndex(position, fromSource);
        if (where < 0) return 0;
        const std::int32_t from = fromSource ? state.srcIndex : state.destIndex;
        const std::int32_t to = fromSource ? state.destIndex : state.srcIndex;
        if (where > 0 || position == from) return to;
        if (state.changed) return Sum(to, fromSource ? state.newLength : state.oldLength);
        return Sum(to, position - from);
    }

private:
    std::int32_t unitAt(std::int32_t position) const {
        std::uint16_t value = 0;
        Load(&value, state.array + position, sizeof(value), function);
        return value;
    }

    void advance(std::int32_t spans) {
        state.srcIndex = Sum(state.srcIndex, Product(spans, state.oldLength));
        if (state.changed) state.replIndex = Sum(state.replIndex, Product(spans, state.newLength));
        state.destIndex = Sum(state.destIndex, Product(spans, state.newLength));
    }

    bool beginShortChange(std::int32_t record) {
        const std::int32_t count = state.coarse ? ShortCount(record) : 1;
        state.oldLength = count * ShortOldLength(record);
        state.newLength = count * ShortNewLength(record);
        return !state.coarse;
    }

    void addShortChange(std::int32_t record) {
        state.oldLength = Sum(state.oldLength, ShortOldLength(record) * ShortCount(record));
        state.newLength = Sum(state.newLength, ShortNewLength(record) * ShortCount(record));
    }

    void addLongChange(std::int32_t record) {
        state.oldLength = Sum(state.oldLength, ReadLength((record >> 6) & 0x3f));
        state.newLength = Sum(state.newLength, ReadLength(record & 0x3f));
    }

    UEditsIteratorObject state;
    const char* function;
};

void Construct(UEditsIteratorObject* self, const std::uint16_t* array, std::int32_t length, std::int8_t onlyChanges,
               std::int8_t coarse, const char* function) {
    UEditsIteratorObject initial{};
    initial.array = array;
    initial.length = length;
    initial.onlyChanges = onlyChanges;
    initial.coarse = coarse;
    Store(self, &initial, IteratorBytes, function);
}

UEditsIteratorObject LoadIterator(const UEditsIteratorObject* self, const char* function) {
    UEditsIteratorObject state{};
    Load(&state, self, IteratorBytes, function);
    return state;
}

template<typename TOperation>
auto Iterate(UEditsIteratorObject* self, const char* function, TOperation operation) {
    const UEditsIteratorObject loaded = LoadIterator(self, function);
    Iterator iterator(loaded, function);
    const auto result = operation(iterator);
    if (std::memcmp(&iterator.State(), &loaded, IteratorBytes) != 0) Store(self, &iterator.State(), IteratorBytes, function);
    return result;
}

void Merge(Edits& edits, const Fields& abFields, const Fields& bcFields, bool& matched, const char* function) {
    Iterator abIterator = Iterator::Fine(abFields, function);
    Iterator bcIterator = Iterator::Fine(bcFields, function);
    const UEditsIteratorObject& ab = abIterator.State();
    const UEditsIteratorObject& bc = bcIterator.State();
    bool abHasNext = true;
    bool bcHasNext = true;
    std::int32_t aLength = 0;
    std::int32_t abLength = 0;
    std::int32_t bcLength = 0;
    std::int32_t cLength = 0;
    std::int32_t pendingA = 0;
    std::int32_t pendingC = 0;
    const auto replace = [&](std::int32_t oldLength, std::int32_t newLength) {
        edits.AddReplace(Sum(pendingA, oldLength), Sum(pendingC, newLength));
        pendingA = pendingC = 0;
    };
    matched = false;
    for (;;) {
        if (bcLength == 0 && bcHasNext && (bcHasNext = bcIterator.Next(false))) {
            bcLength = bc.oldLength;
            cLength = bc.newLength;
            if (bcLength == 0) {
                if (abLength == 0 || !ab.changed) {
                    replace(0, cLength);
                } else {
                    pendingC = Sum(pendingC, cLength);
                }
                continue;
            }
        }
        if (abLength == 0) {
            if (abHasNext && (abHasNext = abIterator.Next(false))) {
                aLength = ab.oldLength;
                abLength = ab.newLength;
                if (abLength == 0) {
                    if (bcLength == bc.oldLength || !bc.changed) {
                        replace(aLength, 0);
                    } else {
                        pendingA = Sum(pendingA, aLength);
                    }
                    continue;
                }
            } else if (bcLength == 0) {
                break;
            } else {
                return;
            }
        }
        if (bcLength == 0) return;
        if (!ab.changed && !bc.changed) {
            if (pendingA != 0 || pendingC != 0) replace(0, 0);
            const std::int32_t unchanged = (std::min)(aLength, cLength);
            edits.AddUnchanged(unchanged);
            abLength = aLength -= unchanged;
            bcLength = cLength -= unchanged;
            continue;
        }
        if (!ab.changed && abLength >= bcLength) {
            replace(bcLength, cLength);
            aLength = abLength -= bcLength;
            bcLength = 0;
            continue;
        }
        if (!bc.changed && abLength <= bcLength) {
            replace(aLength, abLength);
            cLength = bcLength -= abLength;
            abLength = 0;
            continue;
        }
        if (ab.changed && bc.changed && abLength == bcLength) {
            replace(aLength, cLength);
            abLength = bcLength = 0;
            continue;
        }
        pendingA = Sum(pendingA, aLength);
        pendingC = Sum(pendingC, cLength);
        if (abLength < bcLength) {
            bcLength -= abLength;
            cLength = abLength = 0;
        } else {
            abLength -= bcLength;
            aLength = bcLength = 0;
        }
    }
    if (pendingA != 0 || pendingC != 0) replace(0, 0);
    matched = true;
}

std::int32_t FindIndex(UEditsIteratorObject* self, std::int32_t position, bool findSource, const std::int32_t* status, const char* function) {
    if (LoadStatus(status, function) > 0 || position < 0) return -1;
    return Iterate(self, function, [&](Iterator& iterator) { return iterator.FindIndex(position, findSource); });
}

std::int32_t MapIndex(UEditsIteratorObject* self, std::int32_t position, bool fromSource, const std::int32_t* status, const char* function) {
    if (LoadStatus(status, function) > 0 || position < 0) return 0;
    return Iterate(self, function, [&](Iterator& iterator) { return iterator.MapIndex(position, fromSource); });
}

void Destroy(UEditsObject* self, const char* function) {
    Edits(self, function).Release();
}

}

extern "C" {

void APS5_VABI _ZN6icu_685EditsD1Ev_nid_postfix(UEditsObject* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_685EditsD2Ev_nid_postfix(UEditsObject* self) {
    Destroy(self, __func__);
}

UEditsObject* APS5_VABI _ZN6icu_685EditsaSERKS0__nid_postfix(UEditsObject* self, const UEditsObject* other) {
    const Fields from = LoadFields(other, __func__);
    Edits edits(self, __func__);
    edits.Assign(from);
    edits.CopyArray(from.array);
    edits.Commit();
    return self;
}

UEditsObject* APS5_VABI _ZN6icu_685EditsaSEOS0__nid_postfix(UEditsObject* self, UEditsObject* source) {
    const Fields from = LoadFields(source, __func__);
    Edits edits(self, __func__);
    edits.Assign(from);
    edits.MoveArray(source, from);
    return self;
}

UEditsObject* APS5_VABI _ZN6icu_685Edits9copyArrayERKS0__nid_postfix(UEditsObject* self, const UEditsObject* other) {
    Edits edits(self, __func__);
    edits.CopyArray(LoadFields(other, __func__).array);
    edits.Commit();
    return self;
}

UEditsObject* APS5_VABI _ZN6icu_685Edits9moveArrayERS0__nid_postfix(UEditsObject* self, UEditsObject* source) {
    Edits(self, __func__).MoveArray(source, LoadFields(source, __func__));
    return self;
}

void APS5_VABI _ZN6icu_685Edits12releaseArrayEv_nid_postfix(UEditsObject* self) {
    Edits(self, __func__).Release();
}

void APS5_VABI _ZN6icu_685Edits5resetEv_nid_postfix(UEditsObject* self) {
    Edits edits(self, __func__);
    edits.Reset();
    edits.Commit();
}

void APS5_VABI _ZN6icu_685Edits12addUnchangedEi_nid_postfix(UEditsObject* self, std::int32_t unchangedLength) {
    Edits edits(self, __func__);
    edits.AddUnchanged(unchangedLength);
    edits.Commit();
}

void APS5_VABI _ZN6icu_685Edits10addReplaceEii_nid_postfix(UEditsObject* self, std::int32_t oldLength, std::int32_t newLength) {
    Edits edits(self, __func__);
    edits.AddReplace(oldLength, newLength);
    edits.Commit();
}

void APS5_VABI _ZN6icu_685Edits6appendEi_nid_postfix(UEditsObject* self, std::int32_t unit) {
    Edits edits(self, __func__);
    edits.Append(unit);
    edits.Commit();
}

std::int8_t APS5_VABI _ZN6icu_685Edits9growArrayEv_nid_postfix(UEditsObject* self) {
    Edits edits(self, __func__);
    const bool grown = edits.Grow();
    edits.Commit();
    return grown;
}

UEditsObject* APS5_VABI _ZN6icu_685Edits14mergeAndAppendERKS0_S2_R10UErrorCode_nid_postfix(UEditsObject* self, const UEditsObject* ab, const UEditsObject* bc, std::int32_t* status) {
    if (LoadStatus(status, __func__) > 0) return self;
    Edits edits(self, __func__);
    bool matched = true;
    if (edits.Error() <= 0) {
        Merge(edits, LoadFields(ab, __func__), LoadFields(bc, __func__), matched, __func__);
        edits.Commit();
    }
    const std::int32_t error = edits.Error() > 0 ? edits.Error() : matched ? 0 : IllegalArgumentError;
    if (error > 0) Store(status, &error, sizeof(error), __func__);
    return self;
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8lastUnitEv_nid_postfix(const UEditsObject* self) {
    return Edits(const_cast<UEditsObject*>(self), __func__).LastUnit();
}

std::int8_t APS5_VABI _ZNK6icu_685Edits10hasChangesEv_nid_postfix(const UEditsObject* self) {
    return LoadFields(self, __func__).numChanges != 0;
}

std::int8_t APS5_VABI _ZNK6icu_685Edits11copyErrorToER10UErrorCode_nid_postfix(const UEditsObject* self, std::int32_t* status) {
    if (LoadStatus(status, __func__) > 0) return 1;
    const std::int32_t error = LoadFields(self, __func__).errorCode;
    if (error <= 0) return 0;
    Store(status, &error, sizeof(error), __func__);
    return 1;
}

void APS5_VABI _ZN6icu_685Edits8IteratorC1Ev_nid_postfix(UEditsIteratorObject* self) {
    Construct(self, nullptr, 0, 0, 0, __func__);
}

void APS5_VABI _ZN6icu_685Edits8IteratorC2Ev_nid_postfix(UEditsIteratorObject* self) {
    Construct(self, nullptr, 0, 0, 0, __func__);
}

void APS5_VABI _ZN6icu_685Edits8IteratorC1EPKtiaa_nid_postfix(UEditsIteratorObject* self, const std::uint16_t* array, std::int32_t length, std::int8_t onlyChanges, std::int8_t coarse) {
    Construct(self, array, length, onlyChanges, coarse, __func__);
}

void APS5_VABI _ZN6icu_685Edits8IteratorC2EPKtiaa_nid_postfix(UEditsIteratorObject* self, const std::uint16_t* array, std::int32_t length, std::int8_t onlyChanges, std::int8_t coarse) {
    Construct(self, array, length, onlyChanges, coarse, __func__);
}

std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator10readLengthEi_nid_postfix(UEditsIteratorObject* self, std::int32_t head) {
    if (head < OneTrail) return head;
    return Iterate(self, __func__, [&](Iterator& iterator) { return iterator.ReadLength(head); });
}

void APS5_VABI _ZN6icu_685Edits8Iterator17updateNextIndexesEv_nid_postfix(UEditsIteratorObject* self) {
    Iterate(self, __func__, [](Iterator& iterator) { iterator.UpdateNextIndexes(); return true; });
}

void APS5_VABI _ZN6icu_685Edits8Iterator21updatePreviousIndexesEv_nid_postfix(UEditsIteratorObject* self) {
    Iterate(self, __func__, [](Iterator& iterator) { iterator.UpdatePreviousIndexes(); return true; });
}

std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator6noNextEv_nid_postfix(UEditsIteratorObject* self) {
    return Iterate(self, __func__, [](Iterator& iterator) { return iterator.NoNext(); });
}

std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int8_t onlyChanges, std::int32_t* status) {
    if (LoadStatus(status, __func__) > 0) return 0;
    return Iterate(self, __func__, [&](Iterator& iterator) { return iterator.Next(onlyChanges != 0); });
}

std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator8previousER10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t* status) {
    if (LoadStatus(status, __func__) > 0) return 0;
    return Iterate(self, __func__, [](Iterator& iterator) { return iterator.Previous(); });
}

std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator9findIndexEiaR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int8_t findSource, std::int32_t* status) {
    return FindIndex(self, position, findSource != 0, status, __func__);
}

std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator15findSourceIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status) {
    return FindIndex(self, position, true, status, __func__) == 0;
}

std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator20findDestinationIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status) {
    return FindIndex(self, position, false, status, __func__) == 0;
}

std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator31destinationIndexFromSourceIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status) {
    return MapIndex(self, position, true, status, __func__);
}

std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator31sourceIndexFromDestinationIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status) {
    return MapIndex(self, position, false, status, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_685Edits8Iterator9hasChangeEv_nid_postfix(const UEditsIteratorObject* self) {
    return LoadIterator(self, __func__).changed;
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9oldLengthEv_nid_postfix(const UEditsIteratorObject* self) {
    return LoadIterator(self, __func__).oldLength;
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9newLengthEv_nid_postfix(const UEditsIteratorObject* self) {
    return LoadIterator(self, __func__).newLength;
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator11sourceIndexEv_nid_postfix(const UEditsIteratorObject* self) {
    return LoadIterator(self, __func__).srcIndex;
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator16replacementIndexEv_nid_postfix(const UEditsIteratorObject* self) {
    return LoadIterator(self, __func__).replIndex;
}

}
