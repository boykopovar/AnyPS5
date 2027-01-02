// Derived from these icu4c/source/common files at 84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uniset.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unifilt.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/usetiter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unifunct.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/rep.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The notices of rep.h and unistr.cpp, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2012, International Business Machines Corporation and
//   others. All Rights Reserved.
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.
//
// The notice of uniset.cpp, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2015, International Business Machines
//   Corporation and others.  All Rights Reserved.
//
// The notice of unifilt.cpp, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (c) 2001-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.
//
// The notice of usetiter.cpp, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (c) 2002-2006, International Business Machines
//   Corporation and others.  All Rights Reserved.
//
// The notice of unifunct.cpp, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (c) 2002-2004, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UnicodeSetObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libSceIcu/Set.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/uniset.h"
#include "unicode/unistr.h"
#include "unicode/uset.h"
#include "unicode/usetiter.h"
#include "unicode/utf16.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace {

using Slot = const void*;
using LoadRange = void (APS5_VABI*)(void*, std::int32_t);
using CharAt = char16_t (APS5_VABI*)(const void*, std::int32_t);
using Char32At = std::int32_t (APS5_VABI*)(const void*, std::int32_t);
using Contains = std::int8_t (APS5_VABI*)(const void*, std::int32_t);
using Filter = std::int8_t (APS5_VABI*)(std::int32_t, void*);
using Icu::Normalizer2Guest::Status;

constexpr std::size_t StringSize = 64;
constexpr std::size_t StringFlagsOffset = 8;
constexpr std::size_t StringStackOffset = 10;
constexpr std::size_t StringLengthOffset = 12;
constexpr std::size_t StringArrayOffset = 24;
constexpr std::int32_t StringStackCapacity = 27;
constexpr std::int16_t StringBogus = 1;
constexpr std::int16_t StringStackBuffer = 2;
constexpr int StringLengthShift = 5;
constexpr std::uint8_t BogusFlag = 1;
constexpr std::int32_t IsString = -1;
constexpr std::int32_t InitialCapacity = 25;
constexpr std::int32_t MaximumLength = 0x110001;
constexpr std::int32_t SetHigh = 0x110000;
constexpr std::int32_t MaximumSerializedLength = 0x7fff;
constexpr std::size_t LoadRangeSlot = 3;
constexpr std::ptrdiff_t MatcherOffset = 8;
constexpr std::size_t ContainsSlot = 7;
constexpr std::size_t CharAtSlot = 9;
constexpr std::size_t Char32AtSlot = 10;
constexpr std::int32_t Ether = 0xffff;
constexpr std::int32_t Mismatch = 0;
constexpr std::int32_t PartialMatch = 1;
constexpr std::int32_t Match = 2;

struct Object {
    const Slot* vtable;
    const Slot* matcherVtable;
    icu::UnicodeSet* native;
    std::uint8_t unused0[8];
    std::uint8_t flags;
    const void* bmpSet;
    std::uint8_t unused1[40];
    const void* stringSpan;
    std::uint8_t unused2[104];
};

static_assert(sizeof(Object) == 200);
static_assert(offsetof(Object, matcherVtable) == 8 && offsetof(Object, native) == 16);
static_assert(offsetof(Object, flags) == 32 && offsetof(Object, bmpSet) == 40 && offsetof(Object, stringSpan) == 88);

struct Head {
    const Slot* vtable;
    const Slot* matcherVtable;
    icu::UnicodeSet* native;
};

struct State {
    std::uint8_t flags;
    const void* bmpSet;
};

static_assert(offsetof(State, bmpSet) == offsetof(Object, bmpSet) - offsetof(Object, flags));

struct Iterator {
    const Slot* vtable;
    std::int32_t codepoint;
    std::int32_t codepointEnd;
    const void* string;
    const void* set;
    std::int32_t endRange;
    std::int32_t range;
    std::int32_t endElement;
    std::int32_t nextElement;
    std::int32_t nextString;
    std::int32_t stringCount;
    void* cpString;
};

static_assert(sizeof(Iterator) == 64);
static_assert(offsetof(Iterator, set) == 24 && offsetof(Iterator, endElement) == 40 && offsetof(Iterator, cpString) == 56);

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct SetVtables {
    Vtable<33> primary;
    Vtable<6> matcher;
};

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

const char frozenMarker = 0;

const SetVtables& SetTables();
const Vtable<4>& IteratorTable();

Head ReadHead(const void* self) {
    Head head{};
    if (!self || !GuestCopyIn_nid_no_patch(&head, self, sizeof(head))) APS5_INVALID_ARG_EX;
    return head;
}

icu::UnicodeSet* Owned(const void* self) {
    const auto head = ReadHead(self);
    return head.vtable == SetTables().primary.slots && head.native ? head.native : nullptr;
}

const icu::UnicodeSet& Native(const void* self) {
    if (const auto* native = Owned(self)) return *native;
    return *icu::UnicodeSet::fromUSet(Icu::NativeSet(static_cast<const USet*>(self)));
}

icu::UnicodeSet& Mutable(void* self) {
    return const_cast<icu::UnicodeSet&>(Native(self));
}

void Sync(void* self) {
    const auto* native = Owned(self);
    if (!native) return;
    State state{};
    state.flags = native->isBogus() ? BogusFlag : 0;
    state.bmpSet = native->isFrozen() ? &frozenMarker : nullptr;
    auto* target = static_cast<std::uint8_t*>(self) + offsetof(Object, flags);
    if (!GuestCopyOut_nid_no_patch(target, &state, sizeof(state))) APS5_INVALID_ARG_EX;
}

template <typename TCall>
void* Mutate(void* self, TCall call) {
    call(Mutable(self));
    Sync(self);
    return self;
}

void Construct(void* self, std::unique_ptr<icu::UnicodeSet> native) {
    if (!native) throw std::bad_alloc();
    Object object{};
    object.vtable = SetTables().primary.slots;
    object.matcherVtable = SetTables().matcher.slots;
    object.native = native.get();
    object.flags = native->isBogus() ? BogusFlag : 0;
    object.bmpSet = native->isFrozen() ? &frozenMarker : nullptr;
    if (!self || !GuestCopyOut_nid_no_patch(self, &object, sizeof(object))) APS5_INVALID_ARG_EX;
    native.release();
}

void* Create(std::unique_ptr<icu::UnicodeSet> native) {
    if (!native) return nullptr;
    void* memory = uprv_malloc_nid_postfix(sizeof(Object));
    if (!memory) return nullptr;
    Construct(memory, std::move(native));
    return memory;
}

void Destroy(void* self) {
    auto* native = Owned(self);
    if (!native) APS5_INVALID_ARG_EX;
    const Head cleared{};
    if (!GuestCopyOut_nid_no_patch(self, &cleared, sizeof(cleared))) APS5_INVALID_ARG_EX;
    delete native;
}

icu::UnicodeString ReadString(const void* object) {
    unsigned char raw[StringSize];
    if (!object || !GuestCopyIn_nid_no_patch(raw, object, sizeof(raw))) APS5_INVALID_ARG_EX;
    std::int16_t flags = 0;
    std::memcpy(&flags, raw + StringFlagsOffset, sizeof(flags));
    icu::UnicodeString result;
    if (flags & StringBogus) return result;
    std::int32_t length = flags >> StringLengthShift;
    if (flags < 0) std::memcpy(&length, raw + StringLengthOffset, sizeof(length));
    if (length < 0) APS5_INVALID_ARG_EX;
    if (length == 0) return result;
    if (flags & StringStackBuffer) {
        if (length > StringStackCapacity) APS5_INVALID_ARG_EX;
        char16_t units[StringStackCapacity];
        std::memcpy(units, raw + StringStackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(units, length);
        return result;
    }
    const char16_t* array = nullptr;
    std::memcpy(&array, raw + StringArrayOffset, sizeof(array));
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (!array || !GuestCopyIn_nid_no_patch(units.data(), array, units.size() * sizeof(char16_t))) APS5_INVALID_ARG_EX;
    result.setTo(units.data(), length);
    return result;
}

std::int32_t SingleCodePoint(const icu::UnicodeString& text) {
    if (text.length() > 2) return -1;
    if (text.length() == 1) return text.charAt(0);
    const UChar32 codePoint = text.char32At(0);
    return codePoint > 0xffff ? codePoint : -1;
}

std::int32_t StringCount(const icu::UnicodeSet& set) {
    return uset_getItemCount(set.toUSet()) - set.getRangeCount();
}

std::vector<std::int32_t> InversionList(const icu::UnicodeSet& set) {
    std::vector<std::int32_t> list;
    const auto ranges = set.getRangeCount();
    list.reserve(static_cast<std::size_t>(ranges) * 2 + 1);
    for (std::int32_t i = 0; i < ranges; ++i) {
        list.push_back(set.getRangeStart(i));
        list.push_back(set.getRangeEnd(i) + 1);
    }
    if (list.empty() || list.back() != SetHigh) list.push_back(SetHigh);
    return list;
}

bool PropertyOpen(const icu::UnicodeString& pattern, std::int32_t pos) {
    const char16_t first = pattern.charAt(pos);
    const char16_t second = pattern.charAt(pos + 1);
    return (first == u'[' && second == u':') || (first == u'\\' && (second == u'p' || second == u'P' || second == u'N'));
}

Iterator LoadIterator(const void* self) {
    Iterator iterator{};
    if (!self || !GuestCopyIn_nid_no_patch(&iterator, self, sizeof(iterator))) APS5_INVALID_ARG_EX;
    return iterator;
}

void StoreIterator(void* self, const Iterator& iterator) {
    if (!GuestCopyOut_nid_no_patch(self, &iterator, sizeof(iterator))) APS5_INVALID_ARG_EX;
}

Iterator CallLoadRange(void* self, const Iterator& iterator, std::int32_t range) {
    StoreIterator(self, iterator);
    Slot slot = nullptr;
    const auto* address = reinterpret_cast<const std::uint8_t*>(iterator.vtable) + LoadRangeSlot * sizeof(Slot);
    if (!iterator.vtable || !GuestCopyIn_nid_no_patch(&slot, address, sizeof(slot)) || !slot) APS5_INVALID_ARG_EX;
    reinterpret_cast<LoadRange>(const_cast<void*>(slot))(self, range);
    return LoadIterator(self);
}

void ResetIterator(void* self) {
    auto iterator = LoadIterator(self);
    if (!iterator.set) {
        iterator.endRange = -1;
        iterator.stringCount = 0;
    } else {
        const auto& set = Native(iterator.set);
        iterator.endRange = set.getRangeCount() - 1;
        iterator.stringCount = StringCount(set);
    }
    iterator.range = 0;
    iterator.endElement = -1;
    iterator.nextElement = 0;
    if (iterator.endRange >= 0) iterator = CallLoadRange(self, iterator, iterator.range);
    iterator.nextString = 0;
    iterator.string = nullptr;
    StoreIterator(self, iterator);
}

void ConstructIterator(void* self, const void* set) {
    Iterator iterator{};
    iterator.vtable = IteratorTable().slots;
    iterator.set = set;
    if (!self || !GuestCopyOut_nid_no_patch(self, &iterator, sizeof(iterator))) APS5_INVALID_ARG_EX;
    ResetIterator(self);
}

void DestroyIterator(void* self) {
    uprv_deleteUObject_nid_postfix(LoadIterator(self).cpString);
}

std::int8_t Advance(void* self, bool wholeRange) {
    auto iterator = LoadIterator(self);
    if (wholeRange) iterator.string = nullptr;
    if (iterator.nextElement > iterator.endElement && iterator.range < iterator.endRange) {
        ++iterator.range;
        iterator = CallLoadRange(self, iterator, iterator.range);
    } else if (iterator.nextElement > iterator.endElement) {
        if (iterator.nextString >= iterator.stringCount) {
            StoreIterator(self, iterator);
            return 0;
        }
        iterator.codepoint = IsString;
        iterator.string = nullptr;
        ++iterator.nextString;
        StoreIterator(self, iterator);
        return 1;
    }
    if (wholeRange) {
        iterator.codepointEnd = iterator.endElement;
        iterator.codepoint = iterator.nextElement;
        iterator.nextElement = iterator.endElement + 1;
    } else {
        iterator.codepoint = iterator.codepointEnd = iterator.nextElement++;
        iterator.string = nullptr;
    }
    StoreIterator(self, iterator);
    return 1;
}

const void* APS5_VABI ReplaceableClassId(const void*) {
    return nullptr;
}

Slot VirtualSlot(const void* object, std::size_t index) {
    const Slot* table = nullptr;
    Slot slot = nullptr;
    if (!object || !GuestCopyIn_nid_no_patch(&table, object, sizeof(table)) || !table ||
        !GuestCopyIn_nid_no_patch(&slot, table + index, sizeof(slot)) || !slot)
        APS5_INVALID_ARG_EX;
    return slot;
}

char16_t TextCharAt(const void* text, std::int32_t offset) {
    return reinterpret_cast<CharAt>(const_cast<void*>(VirtualSlot(text, CharAtSlot)))(text, offset);
}

std::int32_t TextChar32At(const void* text, std::int32_t offset) {
    return reinterpret_cast<Char32At>(const_cast<void*>(VirtualSlot(text, Char32AtSlot)))(text, offset);
}

std::int32_t ReadOffset(const std::int32_t* offset) {
    std::int32_t value = 0;
    if (!offset || !GuestCopyIn_nid_no_patch(&value, offset, sizeof(value))) APS5_INVALID_ARG_EX;
    return value;
}

void WriteOffset(std::int32_t* offset, std::int32_t value) {
    if (!GuestCopyOut_nid_no_patch(offset, &value, sizeof(value))) APS5_INVALID_ARG_EX;
}

std::int32_t MatchRest(const void* text, std::int32_t start, std::int32_t limit, const icu::UnicodeString& string) {
    std::int32_t length = string.length();
    std::int32_t maxLength = 0;
    if (start < limit) {
        maxLength = std::min(limit - start, length);
        for (std::int32_t i = 1; i < maxLength; ++i)
            if (TextCharAt(text, start + i) != string.charAt(i)) return 0;
    } else {
        maxLength = std::min(start - limit, length);
        --length;
        for (std::int32_t i = 1; i < maxLength; ++i)
            if (TextCharAt(text, start - i) != string.charAt(length - i)) return 0;
    }
    return maxLength;
}

template <typename TContains>
std::int32_t FilterMatches(const void* text, std::int32_t* offset, std::int32_t limit, bool incremental, TContains contains) {
    auto position = ReadOffset(offset);
    std::int32_t c = 0;
    if (position < limit && contains(c = TextChar32At(text, position))) {
        WriteOffset(offset, position + U16_LENGTH(c));
        return Match;
    }
    if (position > limit && contains(c = TextChar32At(text, position))) {
        --position;
        if (position >= 0) position -= U16_LENGTH(TextChar32At(text, position)) - 1;
        WriteOffset(offset, position);
        return Match;
    }
    if (incremental && position == limit) return PartialMatch;
    return Mismatch;
}

std::vector<std::int32_t> ReadList(const std::int32_t* other) {
    if (!other) APS5_INVALID_ARG_EX;
    std::vector<std::int32_t> list;
    for (;;) {
        std::int32_t value = 0;
        if (list.size() >= static_cast<std::size_t>(MaximumLength) || !GuestCopyIn_nid_no_patch(&value, other + list.size(), sizeof(value)))
            APS5_INVALID_ARG_EX;
        if (value > SetHigh || value < 0 || (!list.empty() && value <= list.back())) APS5_INVALID_ARG_EX;
        list.push_back(value);
        if (value == SetHigh) return list;
    }
}

template <typename TMerge>
void MergeList(void* self, const std::int32_t* other, bool skipNull, TMerge merge) {
    auto& set = Mutable(self);
    if (set.isFrozen() || set.isBogus() || (skipNull && !other)) return;
    const auto a = InversionList(set);
    const auto b = ReadList(other);
    const auto list = merge(a, b);
    icu::UnicodeSet result;
    for (std::size_t i = 0; i + 1 < list.size(); i += 2) result.add(list[i], list[i + 1] - 1);
    icu::UnicodeSet current;
    for (std::int32_t i = 0; i < set.getRangeCount(); ++i) current.add(set.getRangeStart(i), set.getRangeEnd(i));
    icu::UnicodeSet removed(current);
    removed.removeAll(result);
    icu::UnicodeSet added(result);
    added.removeAll(current);
    set.removeAll(removed);
    set.addAll(added);
    Sync(self);
}

std::vector<std::int32_t> AddLists(const std::vector<std::int32_t>& list, const std::vector<std::int32_t>& other, std::int32_t polarity) {
    std::vector<std::int32_t> buffer;
    std::size_t i = 0, j = 0;
    std::int32_t a = list[i++];
    std::int32_t b = other[j++];
    for (;;) {
        if (polarity == 0) {
            if (a < b) {
                if (!buffer.empty() && a <= buffer.back()) {
                    a = std::max(list[i], buffer.back());
                    buffer.pop_back();
                } else {
                    buffer.push_back(a);
                    a = list[i];
                }
                ++i;
                polarity ^= 1;
            } else if (b < a) {
                if (!buffer.empty() && b <= buffer.back()) {
                    b = std::max(other[j], buffer.back());
                    buffer.pop_back();
                } else {
                    buffer.push_back(b);
                    b = other[j];
                }
                ++j;
                polarity ^= 2;
            } else {
                if (a == SetHigh) break;
                if (!buffer.empty() && a <= buffer.back()) {
                    a = std::max(list[i], buffer.back());
                    buffer.pop_back();
                } else {
                    buffer.push_back(a);
                    a = list[i];
                }
                ++i;
                polarity ^= 1;
                b = other[j++];
                polarity ^= 2;
            }
        } else if (polarity == 3) {
            if (b <= a) {
                if (a == SetHigh) break;
                buffer.push_back(a);
            } else {
                if (b == SetHigh) break;
                buffer.push_back(b);
            }
            a = list[i++];
            polarity ^= 1;
            b = other[j++];
            polarity ^= 2;
        } else if (polarity == 1) {
            if (a < b) {
                buffer.push_back(a);
                a = list[i++];
                polarity ^= 1;
            } else if (b < a) {
                b = other[j++];
                polarity ^= 2;
            } else {
                if (a == SetHigh) break;
                a = list[i++];
                polarity ^= 1;
                b = other[j++];
                polarity ^= 2;
            }
        } else {
            if (b < a) {
                buffer.push_back(b);
                b = other[j++];
                polarity ^= 2;
            } else if (a < b) {
                a = list[i++];
                polarity ^= 1;
            } else {
                if (a == SetHigh) break;
                a = list[i++];
                polarity ^= 1;
                b = other[j++];
                polarity ^= 2;
            }
        }
    }
    buffer.push_back(SetHigh);
    return buffer;
}

std::vector<std::int32_t> RetainLists(const std::vector<std::int32_t>& list, const std::vector<std::int32_t>& other, std::int32_t polarity) {
    std::vector<std::int32_t> buffer;
    std::size_t i = 0, j = 0;
    std::int32_t a = list[i++];
    std::int32_t b = other[j++];
    for (;;) {
        const bool takeA = polarity == 3 || polarity == 2;
        const bool takeB = polarity == 3 || polarity == 1;
        if (a < b) {
            if (takeA) buffer.push_back(a);
            a = list[i++];
            polarity ^= 1;
        } else if (b < a) {
            if (takeB) buffer.push_back(b);
            b = other[j++];
            polarity ^= 2;
        } else {
            if (a == SetHigh) break;
            if (polarity == 0 || polarity == 3) buffer.push_back(a);
            a = list[i++];
            polarity ^= 1;
            b = other[j++];
            polarity ^= 2;
        }
    }
    buffer.push_back(SetHigh);
    return buffer;
}

std::vector<std::int32_t> ExclusiveOrLists(const std::vector<std::int32_t>& list, const std::vector<std::int32_t>& other, bool complement) {
    std::vector<std::int32_t> buffer;
    std::size_t i = 0, j = 0;
    std::int32_t a = list[i++];
    std::int32_t b = 0;
    if (complement) {
        if (other[j] == 0) b = other[++j];
    } else {
        b = other[j++];
    }
    for (;;) {
        if (a < b) {
            buffer.push_back(a);
            a = list[i++];
        } else if (b < a) {
            buffer.push_back(b);
            b = other[j++];
        } else if (a != SetHigh) {
            a = list[i++];
            b = other[j++];
        } else {
            buffer.push_back(SetHigh);
            return buffer;
        }
    }
}

void* Primary(const void* matcher) {
    return const_cast<std::uint8_t*>(static_cast<const std::uint8_t*>(matcher)) - MatcherOffset;
}

}

const USet* Icu::UnicodeSetObject(const void* object) {
    const auto* native = Owned(object);
    return native ? native->toUSet() : nullptr;
}

void Icu::ApplyIntPropertyValue(void* object, std::int32_t property, std::int32_t value, std::int32_t& status) {
    auto& set = Mutable(object);
    if (set.isFrozen()) return;
    auto code = static_cast<UErrorCode>(status);
    set.applyIntPropertyValue(static_cast<UProperty>(property), value, code);
    status = code;
    Sync(object);
}

extern "C" {

void APS5_VABI _ZN6icu_6811ReplaceableC2ERKS0__nid_postfix(void* self, const void*) {
    static const Vtable<11> table{
        0, nullptr,
        {At(&_ZN6icu_6811ReplaceableD1Ev_nid_postfix),
         At(&_ZN6icu_6811ReplaceableD0Ev_nid_postfix),
         At(&ReplaceableClassId),
         At(&__cxa_pure_virtual_nid_postfix),
         At(&__cxa_pure_virtual_nid_postfix),
         At(&__cxa_pure_virtual_nid_postfix),
         At(&_ZNK6icu_6811Replaceable11hasMetaDataEv_nid_postfix),
         At(&_ZNK6icu_6811Replaceable5cloneEv_nid_postfix),
         At(&__cxa_pure_virtual_nid_postfix),
         At(&__cxa_pure_virtual_nid_postfix),
         At(&__cxa_pure_virtual_nid_postfix)}};
    const Slot* addressPoint = table.slots;
    if (!self || !GuestCopyOut_nid_no_patch(self, &addressPoint, sizeof(addressPoint))) APS5_INVALID_ARG_EX;
}

void APS5_VABI _ZN6icu_6811ReplaceableD0Ev_nid_postfix(void* self) {
    _ZN6icu_6811ReplaceableD1Ev_nid_postfix(self);
    if (self) uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6811ReplaceableD1Ev_nid_postfix(void* self) {
    _ZN6icu_6811ReplaceableD2Ev_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6811ReplaceableD2Ev_nid_postfix(void*) {}

std::int8_t APS5_VABI _ZNK6icu_6811Replaceable11hasMetaDataEv_nid_postfix(const void*) {
    return 1;
}

void* APS5_VABI _ZNK6icu_6811Replaceable5cloneEv_nid_postfix(const void*) {
    return nullptr;
}

char16_t APS5_VABI _ZNK6icu_6811Replaceable6charAtEi_nid_postfix(const void* self, std::int32_t offset) {
    return TextCharAt(self, offset);
}

std::int32_t APS5_VABI _ZNK6icu_6811Replaceable8char32AtEi_nid_postfix(const void* self, std::int32_t offset) {
    return TextChar32At(self, offset);
}

void APS5_VABI _ZN6icu_6810UnicodeSetC2Ev_nid_postfix(void* self) {
    Construct(self, std::make_unique<icu::UnicodeSet>());
}

void APS5_VABI _ZN6icu_6810UnicodeSetC1Ev_nid_postfix(void* self) {
    _ZN6icu_6810UnicodeSetC2Ev_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6810UnicodeSetC2Eii_nid_postfix(void* self, std::int32_t start, std::int32_t end) {
    Construct(self, std::make_unique<icu::UnicodeSet>(start, end));
}

void APS5_VABI _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(void* self, std::int32_t start, std::int32_t end) {
    _ZN6icu_6810UnicodeSetC2Eii_nid_postfix(self, start, end);
}

void APS5_VABI _ZN6icu_6810UnicodeSetC2ERKS0__nid_postfix(void* self, const void* other) {
    Construct(self, std::make_unique<icu::UnicodeSet>(Native(other)));
}

void APS5_VABI _ZN6icu_6810UnicodeSetC1ERKS0__nid_postfix(void* self, const void* other) {
    _ZN6icu_6810UnicodeSetC2ERKS0__nid_postfix(self, other);
}

void APS5_VABI _ZN6icu_6810UnicodeSetC2ERKS0_a_nid_postfix(void* self, const void* other, std::int8_t) {
    Construct(self, std::unique_ptr<icu::UnicodeSet>(Native(other).cloneAsThawed()));
}

void APS5_VABI _ZN6icu_6810UnicodeSetC1ERKS0_a_nid_postfix(void* self, const void* other, std::int8_t asThawed) {
    _ZN6icu_6810UnicodeSetC2ERKS0_a_nid_postfix(self, other, asThawed);
}

void APS5_VABI _ZN6icu_6810UnicodeSetC2EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(void* self, const std::uint16_t* data,
                                                                                           std::int32_t dataLength, std::int32_t serialization,
                                                                                           std::int32_t* error) {
    Status status(error, __func__);
    auto native = std::make_unique<icu::UnicodeSet>();
    if (U_FAILURE(status.Native())) {
        native->setToBogus();
    } else if (serialization != icu::UnicodeSet::kSerialized || !data || dataLength < 1) {
        status.Native() = U_ILLEGAL_ARGUMENT_ERROR;
        native->setToBogus();
    } else {
        std::uint16_t header[2]{};
        if (!GuestCopyIn_nid_no_patch(header, data, sizeof(std::uint16_t))) APS5_INVALID_ARG_EX;
        const std::size_t headerSize = header[0] & 0x8000 ? 2 : 1;
        if (headerSize == 2 && !GuestCopyIn_nid_no_patch(header + 1, data + 1, sizeof(std::uint16_t))) APS5_INVALID_ARG_EX;
        const std::int32_t length = header[0] & 0x7fff;
        const std::int32_t bmpLength = headerSize == 1 ? length : header[1];
        if (bmpLength > length) APS5_INVALID_ARG_EX;
        std::vector<std::uint16_t> units(headerSize + static_cast<std::size_t>(length));
        if (!GuestCopyIn_nid_no_patch(units.data(), data, units.size() * sizeof(std::uint16_t))) APS5_INVALID_ARG_EX;
        native = std::make_unique<icu::UnicodeSet>(units.data(), dataLength, icu::UnicodeSet::kSerialized, status.Native());
    }
    Construct(self, std::move(native));
    status.Store();
}

void APS5_VABI _ZN6icu_6810UnicodeSetC1EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(void* self, const std::uint16_t* data,
                                                                                           std::int32_t dataLength, std::int32_t serialization,
                                                                                           std::int32_t* error) {
    _ZN6icu_6810UnicodeSetC2EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(self, data, dataLength, serialization, error);
}

void APS5_VABI _ZN6icu_6810UnicodeSetD2Ev_nid_postfix(void* self) {
    Destroy(self);
}

void APS5_VABI _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(void* self) {
    Destroy(self);
}

void APS5_VABI _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(void* self) {
    if (!Owned(self)) {
        if (!Icu::ReleaseNativeSet(static_cast<USet*>(self))) APS5_INVALID_ARG_EX;
        return;
    }
    Destroy(self);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZN6icu_6810UnicodeSetaSERKS0__nid_postfix(void* self, const void* other) {
    const auto& source = Native(other);
    return Mutate(self, [&source](icu::UnicodeSet& target) { target = source; });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet8copyFromERKS0_a_nid_postfix(void* self, const void* other, std::int8_t asThawed) {
    const auto& source = Native(other);
    return Mutate(self, [&source, asThawed](icu::UnicodeSet& target) {
        if (&target == &source || target.isFrozen()) return;
        if (!asThawed || source.isBogus()) {
            target = source;
            return;
        }
        const std::unique_ptr<icu::UnicodeSet> thawed(source.cloneAsThawed());
        if (!thawed) throw std::bad_alloc();
        target = *thawed;
    });
}

void* APS5_VABI _ZNK6icu_6810UnicodeSet5cloneEv_nid_postfix(const void* self) {
    return Create(std::make_unique<icu::UnicodeSet>(Native(self)));
}

void* APS5_VABI _ZNK6icu_6810UnicodeSet13cloneAsThawedEv_nid_postfix(const void* self) {
    return Create(std::unique_ptr<icu::UnicodeSet>(Native(self).cloneAsThawed()));
}

void* APS5_VABI _ZN6icu_6810UnicodeSet10createFromERKNS_13UnicodeStringE_nid_postfix(const void* text) {
    const auto string = ReadString(text);
    auto native = std::make_unique<icu::UnicodeSet>();
    if (!string.isEmpty()) native->add(string);
    return Create(std::move(native));
}

void* APS5_VABI _ZN6icu_6810UnicodeSet13createFromAllERKNS_13UnicodeStringE_nid_postfix(const void* text) {
    auto native = std::make_unique<icu::UnicodeSet>();
    native->addAll(ReadString(text));
    return Create(std::move(native));
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix(const void* self, const void* other) {
    return Native(self) == Native(other);
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet8hashCodeEv_nid_postfix(const void* self) {
    return Native(self).hashCode();
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(const void* self) {
    return Native(self).size();
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(const void* self) {
    return Native(self).isEmpty();
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(const void* self, std::int32_t codePoint) {
    return Native(self).contains(codePoint);
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet8containsEii_nid_postfix(const void* self, std::int32_t start, std::int32_t end) {
    return Native(self).contains(start, end);
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet8containsERKNS_13UnicodeStringE_nid_postfix(const void* self, const void* text) {
    const auto string = ReadString(text);
    return !string.isEmpty() && Native(self).contains(string);
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet11containsAllERKS0__nid_postfix(const void* self, const void* other) {
    return Native(self).containsAll(Native(other));
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet11containsAllERKNS_13UnicodeStringE_nid_postfix(const void* self, const void* text) {
    return Native(self).containsAll(ReadString(text));
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet12containsNoneEii_nid_postfix(const void* self, std::int32_t start, std::int32_t end) {
    return Native(self).containsNone(start, end);
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet12containsNoneERKS0__nid_postfix(const void* self, const void* other) {
    return Native(self).containsNone(Native(other));
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet12containsNoneERKNS_13UnicodeStringE_nid_postfix(const void* self, const void* text) {
    return Native(self).containsNone(ReadString(text));
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix(const void* self, std::uint8_t value) {
    const auto& set = Native(self);
    for (std::int32_t i = 0; i < set.getRangeCount(); ++i) {
        const UChar32 low = set.getRangeStart(i);
        const UChar32 high = set.getRangeEnd(i);
        if ((low & ~0xff) == (high & ~0xff)) {
            if ((low & 0xff) <= value && value <= (high & 0xff)) return 1;
        } else if ((low & 0xff) <= value || value <= (high & 0xff)) {
            return 1;
        }
    }
    const auto strings = StringCount(set);
    for (std::int32_t i = 0; i < strings; ++i) {
        std::int32_t length = 0;
        const char16_t* units = uset_getString(set.toUSet(), i, &length);
        if (!units || length <= 0) continue;
        UChar32 first = 0;
        U16_GET(units, 0, 0, length, first);
        if ((first & 0xff) == value) return 1;
    }
    return 0;
}

void APS5_VABI _ZNK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix(const void* self, void* target) {
    const auto& source = Native(self);
    Mutate(target, [&source](icu::UnicodeSet& set) { set.addAll(source); });
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet7indexOfEi_nid_postfix(const void* self, std::int32_t codePoint) {
    return Native(self).indexOf(codePoint);
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet6charAtEi_nid_postfix(const void* self, std::int32_t index) {
    return Native(self).charAt(index);
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet13getRangeCountEv_nid_postfix(const void* self) {
    return Native(self).getRangeCount();
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet13getRangeStartEi_nid_postfix(const void* self, std::int32_t index) {
    return Native(self).getRangeStart(index);
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet11getRangeEndEi_nid_postfix(const void* self, std::int32_t index) {
    return Native(self).getRangeEnd(index);
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet13findCodePointEi_nid_postfix(const void* self, std::int32_t codePoint) {
    const auto list = InversionList(Native(self));
    if (codePoint < list[0]) return 0;
    std::int32_t low = 0;
    std::int32_t high = static_cast<std::int32_t>(list.size()) - 1;
    if (low >= high || codePoint >= list[static_cast<std::size_t>(high) - 1]) return high;
    for (;;) {
        const std::int32_t middle = (low + high) >> 1;
        if (middle == low) break;
        if (codePoint < list[static_cast<std::size_t>(middle)]) high = middle;
        else low = middle;
    }
    return high;
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet10hasStringsEv_nid_postfix(const void* self) {
    return Native(self).hasStrings();
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet11stringsSizeEv_nid_postfix(const void* self) {
    return StringCount(Native(self));
}

std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet15stringsContainsERKNS_13UnicodeStringE_nid_postfix(const void* self, const void* text) {
    const auto string = ReadString(text);
    return !string.isEmpty() && SingleCodePoint(string) < 0 && Native(self).contains(string);
}

std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet9serializeEPtiR10UErrorCode_nid_postfix(const void* self, std::uint16_t* destination,
                                                                                    std::int32_t capacity, std::int32_t* error) {
    const auto& set = Native(self);
    Status status(error, __func__);
    const auto bound = std::min(capacity, 2 * MaximumSerializedLength + 2);
    std::vector<std::uint16_t> output(destination && bound > 0 ? static_cast<std::size_t>(bound) : 0u);
    const auto length = set.serialize(output.empty() ? nullptr : output.data(), output.empty() ? capacity : bound, status.Native());
    if (U_SUCCESS(status.Native()) && !output.empty()) {
        const auto written = std::min<std::size_t>(static_cast<std::size_t>(length), output.size());
        if (!GuestCopyOut_nid_no_patch(destination, output.data(), written * sizeof(std::uint16_t))) APS5_INVALID_ARG_EX;
    }
    status.Store();
    return length;
}

std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(const void* text) {
    return SingleCodePoint(ReadString(text));
}

std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(std::int32_t minimum) {
    if (minimum < InitialCapacity) return minimum + InitialCapacity;
    if (minimum <= 2500) return 5 * minimum;
    const auto doubled = static_cast<std::int32_t>(static_cast<std::uint32_t>(minimum) * 2u);
    return std::min(doubled, MaximumLength);
}

std::int8_t APS5_VABI _ZN6icu_6810UnicodeSet16resemblesPatternERKNS_13UnicodeStringEi_nid_postfix(const void* text, std::int32_t pos) {
    const auto pattern = ReadString(text);
    if (std::int64_t{pos} + 1 < pattern.length() && pattern.charAt(pos) == u'[') return 1;
    return std::int64_t{pos} + 5 <= pattern.length() && PropertyOpen(pattern, pos);
}

std::int8_t APS5_VABI _ZN6icu_6810UnicodeSet24resemblesPropertyPatternERKNS_13UnicodeStringEi_nid_postfix(const void* text, std::int32_t pos) {
    const auto pattern = ReadString(text);
    return std::int64_t{pos} + 5 <= pattern.length() && PropertyOpen(pattern, pos);
}

void* APS5_VABI _ZN6icu_6810UnicodeSet3setEii_nid_postfix(void* self, std::int32_t start, std::int32_t end) {
    return Mutate(self, [start, end](icu::UnicodeSet& set) { set.set(start, end); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet3addEi_nid_postfix(void* self, std::int32_t codePoint) {
    return Mutate(self, [codePoint](icu::UnicodeSet& set) { set.add(codePoint); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet3addEii_nid_postfix(void* self, std::int32_t start, std::int32_t end) {
    return Mutate(self, [start, end](icu::UnicodeSet& set) { set.add(start, end); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    const auto string = ReadString(text);
    return Mutate(self, [&string](icu::UnicodeSet& set) {
        if (!string.isEmpty()) set.add(string);
    });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6retainEi_nid_postfix(void* self, std::int32_t codePoint) {
    return Mutate(self, [codePoint](icu::UnicodeSet& set) { set.retain(codePoint); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6retainEii_nid_postfix(void* self, std::int32_t start, std::int32_t end) {
    return Mutate(self, [start, end](icu::UnicodeSet& set) { set.retain(start, end); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6removeEi_nid_postfix(void* self, std::int32_t codePoint) {
    return Mutate(self, [codePoint](icu::UnicodeSet& set) { set.remove(codePoint); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6removeEii_nid_postfix(void* self, std::int32_t start, std::int32_t end) {
    return Mutate(self, [start, end](icu::UnicodeSet& set) { set.remove(start, end); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6removeERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    const auto string = ReadString(text);
    return Mutate(self, [&string](icu::UnicodeSet& set) {
        if (!string.isEmpty()) set.remove(string);
    });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet10complementEv_nid_postfix(void* self) {
    return Mutate(self, [](icu::UnicodeSet& set) { set.complement(); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet10complementEi_nid_postfix(void* self, std::int32_t codePoint) {
    return Mutate(self, [codePoint](icu::UnicodeSet& set) { set.complement(codePoint); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet10complementEii_nid_postfix(void* self, std::int32_t start, std::int32_t end) {
    return Mutate(self, [start, end](icu::UnicodeSet& set) { set.complement(start, end); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet10complementERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    const auto string = ReadString(text);
    return Mutate(self, [&string](icu::UnicodeSet& set) {
        if (!string.isEmpty()) set.complement(string);
    });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6addAllERKS0__nid_postfix(void* self, const void* other) {
    const auto& source = Native(other);
    return Mutate(self, [&source](icu::UnicodeSet& set) { set.addAll(source); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet9retainAllERKS0__nid_postfix(void* self, const void* other) {
    const auto& source = Native(other);
    return Mutate(self, [&source](icu::UnicodeSet& set) { set.retainAll(source); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet9removeAllERKS0__nid_postfix(void* self, const void* other) {
    const auto& source = Native(other);
    return Mutate(self, [&source](icu::UnicodeSet& set) { set.removeAll(source); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet13complementAllERKS0__nid_postfix(void* self, const void* other) {
    const auto& source = Native(other);
    return Mutate(self, [&source](icu::UnicodeSet& set) { set.complementAll(source); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6addAllERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    const auto string = ReadString(text);
    return Mutate(self, [&string](icu::UnicodeSet& set) { set.addAll(string); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet9retainAllERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    const auto string = ReadString(text);
    return Mutate(self, [&string](icu::UnicodeSet& set) { set.retainAll(string); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet9removeAllERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    const auto string = ReadString(text);
    return Mutate(self, [&string](icu::UnicodeSet& set) { set.removeAll(string); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet13complementAllERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    const auto string = ReadString(text);
    return Mutate(self, [&string](icu::UnicodeSet& set) { set.complementAll(string); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet16removeAllStringsEv_nid_postfix(void* self) {
    return Mutate(self, [](icu::UnicodeSet& set) { set.removeAllStrings(); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet5clearEv_nid_postfix(void* self) {
    return Mutate(self, [](icu::UnicodeSet& set) { set.clear(); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet7compactEv_nid_postfix(void* self) {
    return Mutate(self, [](icu::UnicodeSet& set) { set.compact(); });
}

void* APS5_VABI _ZN6icu_6810UnicodeSet6freezeEv_nid_postfix(void* self) {
    return Mutate(self, [](icu::UnicodeSet& set) { set.freeze(); });
}

void APS5_VABI _ZN6icu_6810UnicodeSet10setToBogusEv_nid_postfix(void* self) {
    Mutate(self, [](icu::UnicodeSet& set) { set.setToBogus(); });
}

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC2Ev_nid_postfix(void* self) {
    ConstructIterator(self, nullptr);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC1Ev_nid_postfix(void* self) {
    ConstructIterator(self, nullptr);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC2ERKNS_10UnicodeSetE_nid_postfix(void* self, const void* set) {
    ConstructIterator(self, set);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC1ERKNS_10UnicodeSetE_nid_postfix(void* self, const void* set) {
    ConstructIterator(self, set);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorD2Ev_nid_postfix(void* self) {
    DestroyIterator(self);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorD1Ev_nid_postfix(void* self) {
    DestroyIterator(self);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorD0Ev_nid_postfix(void* self) {
    DestroyIterator(self);
    uprv_free_nid_postfix(self);
}

std::int8_t APS5_VABI _ZN6icu_6818UnicodeSetIterator4nextEv_nid_postfix(void* self) {
    return Advance(self, false);
}

std::int8_t APS5_VABI _ZN6icu_6818UnicodeSetIterator9nextRangeEv_nid_postfix(void* self) {
    return Advance(self, true);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIterator5resetEv_nid_postfix(void* self) {
    ResetIterator(self);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIterator5resetERKNS_10UnicodeSetE_nid_postfix(void* self, const void* set) {
    auto iterator = LoadIterator(self);
    iterator.set = set;
    StoreIterator(self, iterator);
    ResetIterator(self);
}

void APS5_VABI _ZN6icu_6818UnicodeSetIterator9loadRangeEi_nid_postfix(void* self, std::int32_t range) {
    auto iterator = LoadIterator(self);
    const auto& set = Native(iterator.set);
    iterator.nextElement = set.getRangeStart(range);
    iterator.endElement = set.getRangeEnd(range);
    StoreIterator(self, iterator);
}

const void* APS5_VABI _ZN6icu_6818UnicodeSetIterator16getStaticClassIDEv_nid_postfix() {
    return icu::UnicodeSetIterator::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_6818UnicodeSetIterator17getDynamicClassIDEv_nid_postfix(const void*) {
    return icu::UnicodeSetIterator::getStaticClassID();
}

void APS5_VABI _ZN6icu_6814UnicodeFunctorD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeFunctorD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeFunctorD0Ev_nid_postfix(void* self) {
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6814UnicodeFunctor9toMatcherEv_nid_postfix(const void*) {
    return nullptr;
}

void* APS5_VABI _ZNK6icu_6814UnicodeFunctor10toReplacerEv_nid_postfix(const void*) {
    return nullptr;
}

void APS5_VABI _ZN6icu_6813UnicodeFilterD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813UnicodeFilterD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813UnicodeFilterD0Ev_nid_postfix(void* self) {
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix(const void* self) {
    return self ? const_cast<std::uint8_t*>(static_cast<const std::uint8_t*>(self)) + MatcherOffset : nullptr;
}

void APS5_VABI _ZN6icu_6813UnicodeFilter7setDataEPKNS_23TransliterationRuleDataE_nid_postfix(void*, const void*) {}

void APS5_VABI _ZN6icu_6814UnicodeMatcherD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeMatcherD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeMatcherD0Ev_nid_postfix(void* self) {
    _ZdlPv_nid_postfix(self);
}

void APS5_VABI _ZThn8_N6icu_6810UnicodeSetD1Ev_nid_postfix(void* self) {
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(Primary(self));
}

void APS5_VABI _ZThn8_N6icu_6810UnicodeSetD0Ev_nid_postfix(void* self) {
    _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(Primary(self));
}

std::int8_t APS5_VABI _ZThn8_NK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix(const void* self, std::uint8_t value) {
    return _ZNK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix(Primary(self), value);
}

void APS5_VABI _ZThn8_NK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix(const void* self, void* target) {
    _ZNK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix(Primary(self), target);
}

void APS5_VABI _ZThn8_N6icu_6813UnicodeFilterD1Ev_nid_postfix(void* self) {
    _ZN6icu_6813UnicodeFilterD1Ev_nid_postfix(Primary(self));
}

void APS5_VABI _ZThn8_N6icu_6813UnicodeFilterD0Ev_nid_postfix(void* self) {
    _ZN6icu_6813UnicodeFilterD0Ev_nid_postfix(Primary(self));
}

std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix(void* self, const void* text, std::int32_t* offset,
                                                                                         std::int32_t limit, std::int8_t incremental) {
    const auto& set = Native(self);
    const auto position = ReadOffset(offset);
    if (position == limit) {
        if (!set.contains(Ether)) return Mismatch;
        return incremental ? PartialMatch : Match;
    }
    if (StringCount(set) > 0) {
        const bool forward = position < limit;
        const char16_t first = TextCharAt(text, position);
        std::int32_t highWaterLength = 0;
        icu::UnicodeSetIterator items(set);
        while (items.nextRange()) {
            if (!items.isString()) continue;
            const auto& trial = items.getString();
            const char16_t c = trial.charAt(forward ? 0 : trial.length() - 1);
            if (forward && c > first) break;
            if (c != first) continue;
            const auto matchLength = MatchRest(text, position, limit, trial);
            if (incremental && matchLength == (forward ? limit - position : position - limit)) return PartialMatch;
            if (matchLength == trial.length()) {
                highWaterLength = std::max(highWaterLength, matchLength);
                if (forward && matchLength < highWaterLength) break;
            }
        }
        if (highWaterLength != 0) {
            WriteOffset(offset, forward ? position + highWaterLength : position - highWaterLength);
            return Match;
        }
    }
    return FilterMatches(text, offset, limit, incremental != 0, [&set](std::int32_t c) { return set.contains(c) != 0; });
}

std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet9matchRestERKNS_11ReplaceableEiiRKNS_13UnicodeStringE_nid_postfix(const void* text, std::int32_t start,
                                                                                                             std::int32_t limit, const void* string) {
    return MatchRest(text, start, limit, ReadString(string));
}

std::int32_t APS5_VABI _ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(void* self, const void* text, std::int32_t* offset,
                                                                                            std::int32_t limit, std::int8_t incremental) {
    return FilterMatches(text, offset, limit, incremental != 0, [self](std::int32_t c) {
        return reinterpret_cast<Contains>(const_cast<void*>(VirtualSlot(self, ContainsSlot)))(self, c) != 0;
    });
}

std::int32_t APS5_VABI _ZThn8_N6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix(void* self, const void* text, std::int32_t* offset,
                                                                                              std::int32_t limit, std::int8_t incremental) {
    return _ZN6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix(Primary(self), text, offset, limit, incremental);
}

std::int32_t APS5_VABI _ZThn8_N6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(void* self, const void* text, std::int32_t* offset,
                                                                                                 std::int32_t limit, std::int8_t incremental) {
    return _ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(Primary(self), text, offset, limit, incremental);
}

void APS5_VABI _ZN6icu_6810UnicodeSet3addEPKiia_nid_postfix(void* self, const std::int32_t* other, std::int32_t, std::int8_t polarity) {
    MergeList(self, other, true, [polarity](const auto& a, const auto& b) {
        if (polarity < 0 || polarity > 3) APS5_INVALID_ARG_EX;
        return AddLists(a, b, polarity);
    });
}

void APS5_VABI _ZN6icu_6810UnicodeSet6retainEPKiia_nid_postfix(void* self, const std::int32_t* other, std::int32_t, std::int8_t polarity) {
    MergeList(self, other, false, [polarity](const auto& a, const auto& b) {
        if (polarity < 0 || polarity > 3) APS5_INVALID_ARG_EX;
        return RetainLists(a, b, polarity);
    });
}

void APS5_VABI _ZN6icu_6810UnicodeSet11exclusiveOrEPKiia_nid_postfix(void* self, const std::int32_t* other, std::int32_t, std::int8_t polarity) {
    MergeList(self, other, false, [polarity](const auto& a, const auto& b) { return ExclusiveOrLists(a, b, polarity == 1 || polarity == 2); });
}

void APS5_VABI _ZN6icu_6810UnicodeSet11applyFilterEPFaiPvES1_PKS0_R10UErrorCode_nid_postfix(void* self, Filter filter, void* context,
                                                                                         const void* inclusions, std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.Native())) return;
    auto& set = Mutable(self);
    set.clear();
    const auto& source = Native(inclusions);
    std::int32_t startHasProperty = -1;
    const auto ranges = source.getRangeCount();
    for (std::int32_t j = 0; j < ranges; ++j) {
        const auto end = source.getRangeEnd(j);
        for (auto c = source.getRangeStart(j); c <= end; ++c) {
            if (!filter) APS5_INVALID_ARG_EX;
            if (filter(c, context)) {
                if (startHasProperty < 0) startHasProperty = c;
            } else if (startHasProperty >= 0) {
                set.add(startHasProperty, c - 1);
                startHasProperty = -1;
            }
        }
    }
    if (startHasProperty >= 0) set.add(startHasProperty, 0x10ffff);
    if (set.isBogus() && U_SUCCESS(status.Native())) status.Native() = U_MEMORY_ALLOCATION_ERROR;
    Sync(self);
    status.Store();
}

}

namespace {

const SetVtables& SetTables() {
    static const SetVtables tables{
        {0, nullptr,
         {At(&_ZN6icu_6810UnicodeSetD1Ev_nid_postfix), At(&_ZN6icu_6810UnicodeSetD0Ev_nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet17getDynamicClassIDEv_nid_postfix), At(&_ZNK6icu_6810UnicodeSet5cloneEv_nid_postfix),
          At(&_ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix), At(&_ZNK6icu_6814UnicodeFunctor10toReplacerEv_nid_postfix),
          At(&_ZN6icu_6813UnicodeFilter7setDataEPKNS_23TransliterationRuleDataE_nid_postfix), At(&_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix),
          At(&_ZN6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix), At(&_ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet8hashCodeEv_nid_postfix), At(&_ZNK6icu_6810UnicodeSet9toPatternERNS_13UnicodeStringEa_nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix), At(&_ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet8containsEii_nid_postfix), At(&_ZNK6icu_6810UnicodeSet11containsAllERKS0__nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix), At(&_ZN6icu_6810UnicodeSet3addEii_nid_postfix),
          At(&_ZN6icu_6810UnicodeSet6retainEii_nid_postfix), At(&_ZN6icu_6810UnicodeSet6removeEii_nid_postfix),
          At(&_ZN6icu_6810UnicodeSet10complementEv_nid_postfix), At(&_ZN6icu_6810UnicodeSet10complementEii_nid_postfix),
          At(&_ZN6icu_6810UnicodeSet6addAllERKS0__nid_postfix), At(&_ZN6icu_6810UnicodeSet9retainAllERKS0__nid_postfix),
          At(&_ZN6icu_6810UnicodeSet9removeAllERKS0__nid_postfix), At(&_ZN6icu_6810UnicodeSet13complementAllERKS0__nid_postfix),
          At(&_ZN6icu_6810UnicodeSet5clearEv_nid_postfix), At(&_ZN6icu_6810UnicodeSet16removeAllStringsEv_nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet13getRangeCountEv_nid_postfix), At(&_ZNK6icu_6810UnicodeSet13getRangeStartEi_nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet11getRangeEndEi_nid_postfix), At(&_ZN6icu_6810UnicodeSet7compactEv_nid_postfix),
          At(&_ZNK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix)}},
        {-MatcherOffset, nullptr,
         {At(&_ZThn8_N6icu_6810UnicodeSetD1Ev_nid_postfix), At(&_ZThn8_N6icu_6810UnicodeSetD0Ev_nid_postfix),
          At(&_ZThn8_N6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix),
          At(&_ZThn8_NK6icu_6810UnicodeSet9toPatternERNS_13UnicodeStringEa_nid_postfix),
          At(&_ZThn8_NK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix), At(&_ZThn8_NK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix)}}};
    return tables;
}

const Vtable<4>& IteratorTable() {
    static const Vtable<4> table{0, nullptr,
                                 {At(&_ZN6icu_6818UnicodeSetIteratorD1Ev_nid_postfix), At(&_ZN6icu_6818UnicodeSetIteratorD0Ev_nid_postfix),
                                  At(&_ZNK6icu_6818UnicodeSetIterator17getDynamicClassIDEv_nid_postfix),
                                  At(&_ZN6icu_6818UnicodeSetIterator9loadRangeEi_nid_postfix)}};
    return table;
}

}
