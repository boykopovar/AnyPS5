// Derived from the following files of icu4c/source/common@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr_case.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/unistr.h
//
// The notice of unistr.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   ******************************************************************************
//   * Copyright (C) 1999-2016, International Business Machines Corporation and
//   * others. All Rights Reserved.
//   ******************************************************************************
//
// The notice of unistr_case.cpp, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   *******************************************************************************
//   *
//   *   Copyright (C) 1999-2014, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   *
//   *******************************************************************************
//
// The notice of unistr.h, verbatim:
//   // © 2016 and later: Unicode, Inc. and others.
//   // License & terms of use: http://www.unicode.org/copyright.html
//   /*
//   **********************************************************************
//   *   Copyright (C) 1998-2016, International Business Machines
//   *   Corporation and others.  All Rights Reserved.
//   **********************************************************************

#include "prx/libSceIcu/UnicodeStringObject.hpp"
#include "prx/libSceIcu/CanonicalIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "unicode/casemap.h"
#include "unicode/edits.h"
#include "unicode/stringoptions.h"
#include "unicode/unistr.h"
#include "unicode/ustring.h"
#include "unicode/utf16.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

std::int32_t Icu::AddToStringReferenceCount(char16_t* array, std::int32_t delta, const char* function) {
    auto* const count = reinterpret_cast<std::int32_t*>(array) - 1;
    const GuestArena::HostWrite guard(count, sizeof(*count));
    if (!guard.Open() || !GuestWritable_nid_no_patch(count, sizeof(*count))) GuestFault_nid_no_patch(function);
    return std::atomic_ref<std::int32_t>(*count).fetch_add(delta, std::memory_order_acq_rel) + delta;
}

namespace {

constexpr std::int32_t IsBogus = 1;
constexpr std::int32_t UsingStackBuffer = 2;
constexpr std::int32_t RefCounted = 4;
constexpr std::int32_t BufferIsReadonly = 8;
constexpr std::int32_t OpenGetBuffer = 16;
constexpr std::int32_t AllStorageFlags = 0x1f;
constexpr std::int32_t ShortString = UsingStackBuffer;
constexpr std::int32_t LongString = RefCounted;
constexpr std::int32_t ReadonlyAlias = BufferIsReadonly;
constexpr std::int32_t WritableAlias = 0;
constexpr std::int32_t LengthShift = 5;
constexpr std::int32_t LengthIsLarge = 0xffe0;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;
constexpr std::int32_t MaxLength = (std::numeric_limits<std::int32_t>::max)();
constexpr char32_t Substitute = 0xfffd;

template<typename Value>
Value Get(const Value* source, const char* function) {
    Value value;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(function);
    return value;
}

template<typename Value>
void Put(Value* destination, const Value& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(function);
}

template<typename Unit>
std::basic_string<Unit> Read(const Unit* source, std::int32_t count, const char* function) {
    std::basic_string<Unit> units(static_cast<std::size_t>((std::max)(count, 0)), Unit{});
    if (!GuestCopyIn_nid_no_patch(units.data(), source, units.size() * sizeof(Unit))) GuestFault_nid_no_patch(function);
    return units;
}

template<typename Unit>
void Write(Unit* destination, std::basic_string_view<Unit> units, const char* function) {
    if (!GuestCopyOut_nid_no_patch(destination, units.data(), units.size() * sizeof(Unit))) GuestFault_nid_no_patch(function);
}

template<typename Unit>
std::basic_string<Unit> ReadTerminated(const Unit* source, const char* function) {
    constexpr std::size_t BlockUnits = 64 / sizeof(Unit);
    std::basic_string<Unit> units;
    for (;;) {
        const auto count = BlockUnits - reinterpret_cast<std::uintptr_t>(source + units.size()) / sizeof(Unit) % BlockUnits;
        const auto block = Read(source + units.size(), static_cast<std::int32_t>(count), function);
        const auto end = block.find(Unit{});
        units.append(block, 0, end);
        if (end != block.npos) return units;
    }
}

template<typename Unit>
std::basic_string<Unit> ReadText(const Unit* source, std::int32_t length, const char* function) {
    return length < 0 ? ReadTerminated(source, function) : Read(source, length, function);
}

std::int32_t GrowCapacity(std::int32_t length) {
    const auto growth = (length >> 2) + 128;
    return growth <= MaxCapacity - length ? length + growth : MaxCapacity;
}

std::int8_t Sign(std::int32_t value) {
    return static_cast<std::int8_t>(value < 0 ? -1 : value > 0);
}

std::u16string Units(char32_t codePoint) {
    if (codePoint > 0x10ffff) return {};
    if (codePoint <= 0xffff) return std::u16string(1, static_cast<char16_t>(codePoint));
    return {static_cast<char16_t>(U16_LEAD(codePoint)), static_cast<char16_t>(U16_TRAIL(codePoint))};
}

const void* const* Methods();

class String {
public:
    String(Icu::UnicodeString* self, const char* function) : self(self), function(function), object(Get(self, function)) {}
    String(const Icu::UnicodeString* self, const char* function) : String(const_cast<Icu::UnicodeString*>(self), function) {}

    static String Construct(void* memory, const char* function, std::int32_t flags = ShortString) {
        String result(static_cast<Icu::UnicodeString*>(memory), function);
        result.object.methods = Methods();
        result.SetFlags(flags);
        return result;
    }

    Icu::UnicodeString* Commit() const {
        Put(self, object, function);
        return self;
    }

    std::int32_t Flags() const { return static_cast<std::uint16_t>(object.stack.flags); }
    bool Bogus() const { return (Flags() & IsBogus) != 0; }
    bool Writable() const { return (Flags() & (OpenGetBuffer | IsBogus)) == 0; }
    bool OnStack() const { return (Flags() & UsingStackBuffer) != 0; }
    bool Open() const { return (Flags() & OpenGetBuffer) != 0; }
    bool BufferWritable() const { return (Flags() & (OpenGetBuffer | IsBogus | BufferIsReadonly)) == 0 && ((Flags() & RefCounted) == 0 || RefCount() == 1); }
    std::int32_t Length() const { return object.stack.flags >= 0 ? object.stack.flags >> LengthShift : object.heap.length; }
    std::int32_t Capacity() const { return OnStack() ? StackCapacity : object.heap.capacity; }
    char16_t* Array() const { return OnStack() ? self->stack.buffer : object.heap.array; }
    const char16_t* Buffer() const { return (Flags() & (IsBogus | OpenGetBuffer)) != 0 ? nullptr : Array(); }

    std::u16string Content(std::int32_t start, std::int32_t length) const {
        if (length <= 0) return {};
        if (OnStack()) return std::u16string(object.stack.buffer + start, static_cast<std::size_t>(length));
        return Read(object.heap.array + start, length, function);
    }
    std::u16string Content() const { return Content(0, Length()); }

    void Store(std::int32_t start, std::u16string_view units) {
        if (OnStack()) std::copy(units.begin(), units.end(), object.stack.buffer + start);
        else Write(object.heap.array + start, units, function);
    }

    std::int32_t AddRef() const { return Icu::AddToStringReferenceCount(object.heap.array, 1, function); }
    std::int32_t RemoveRef() const { return Icu::AddToStringReferenceCount(object.heap.array, -1, function); }
    std::int32_t RefCount() const { return Get(reinterpret_cast<const std::int32_t*>(object.heap.array) - 1, function); }

    void PinIndex(std::int32_t& index) const { index = std::clamp(index, 0, Length()); }
    void PinIndices(std::int32_t& start, std::int32_t& length) const {
        PinIndex(start);
        length = std::clamp(length, 0, Length() - start);
    }

    void SetLength(std::int32_t length) {
        if (length <= MaxShortLength) {
            SetFlags((Flags() & AllStorageFlags) | (length << LengthShift));
        } else {
            SetFlags(Flags() | LengthIsLarge);
            object.heap.length = length;
        }
    }
    void SetArray(char16_t* array, std::int32_t length, std::int32_t capacity) {
        SetLength(length);
        object.heap.array = array;
        object.heap.capacity = capacity;
    }
    void SetEmpty() { SetFlags(ShortString); }
    void ReleaseArray() const {
        if ((Flags() & RefCounted) != 0 && RemoveRef() == 0) Free(object.heap.array);
    }
    void SetBogus() {
        ReleaseArray();
        MarkBogus();
    }
    void UnBogus() {
        if (Bogus()) SetEmpty();
    }

    bool Allocate(std::int32_t capacity) {
        if (capacity <= StackCapacity) {
            SetEmpty();
            return true;
        }
        if (capacity <= MaxCapacity) {
            const auto bytes = (sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1u) * sizeof(char16_t) + 15u) & ~std::size_t{15};
            auto* const memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
            if (memory != nullptr) {
                Put(memory, 1, function);
                object.heap.array = reinterpret_cast<char16_t*>(memory + 1);
                object.heap.capacity = static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t));
                SetFlags(LongString);
                return true;
            }
        }
        MarkBogus();
        return false;
    }

    bool CloneIfNeeded(std::int32_t newCapacity = -1, std::int32_t growCapacity = -1, bool copyContent = true, bool force = false, char16_t** unused = nullptr) {
        if (newCapacity == -1) newCapacity = Capacity();
        if (!Writable()) return false;
        if (!force && (Flags() & BufferIsReadonly) == 0 && ((Flags() & RefCounted) == 0 || RefCount() <= 1) && newCapacity <= Capacity()) return true;
        if (growCapacity < 0) growCapacity = newCapacity;
        else if (newCapacity <= StackCapacity && growCapacity > StackCapacity) growCapacity = StackCapacity;
        const auto before = object;
        const auto flags = Flags();
        const auto content = copyContent ? Content() : std::u16string();
        if (!Allocate(growCapacity) && !(newCapacity < growCapacity && Allocate(newCapacity))) {
            if ((flags & UsingStackBuffer) == 0) object.heap.array = before.heap.array;
            SetFlags(flags);
            SetBogus();
            return false;
        }
        const auto kept = (std::min)(static_cast<std::int32_t>(content.size()), Capacity());
        Store(0, std::u16string_view(content).substr(0, static_cast<std::size_t>(kept)));
        SetLength(kept);
        if ((flags & RefCounted) != 0 && Icu::AddToStringReferenceCount(before.heap.array, -1, function) == 0) {
            if (unused == nullptr) Free(before.heap.array);
            else *unused = before.heap.array;
        }
        return true;
    }

    void Append(std::u16string_view units) {
        if (!Writable() || units.empty()) return;
        const auto oldLength = Length();
        if (units.size() > static_cast<std::size_t>(MaxLength - oldLength)) return SetBogus();
        const auto newLength = oldLength + static_cast<std::int32_t>(units.size());
        if ((newLength > Capacity() || !BufferWritable()) && !CloneIfNeeded(newLength, GrowCapacity(newLength))) return;
        Store(oldLength, units);
        SetLength(newLength);
    }

    void Append(const char16_t* source, std::int32_t start, std::int32_t length) {
        if (!Writable() || length == 0 || source == nullptr) return;
        if (length > MaxLength - Length()) return SetBogus();
        Append(ReadText(source + start, length, function));
    }

    void Append(const String& source, std::int32_t start, std::int32_t length) {
        if (length == 0) return;
        source.PinIndices(start, length);
        Append(source.Content(start, length));
    }

    void Replace(std::int32_t start, std::int32_t length, std::u16string_view units, bool nothingGiven) {
        if (!Writable()) return;
        const auto oldLength = Length();
        if ((Flags() & BufferIsReadonly) != 0 && nothingGiven) {
            if (start == 0) {
                PinIndex(length);
                object.heap.array += length;
                object.heap.capacity -= length;
                return SetLength(oldLength - length);
            }
            PinIndex(start);
            if (length >= oldLength - start) {
                SetLength(start);
                object.heap.capacity = start;
                return;
            }
        }
        if (start == oldLength) return Append(units);
        PinIndices(start, length);
        const auto kept = oldLength - length;
        if (units.size() > static_cast<std::size_t>(MaxLength - kept)) return SetBogus();
        const auto added = static_cast<std::int32_t>(units.size());
        const auto newLength = kept + added;
        const auto head = Content(0, start);
        const auto tail = length != added || !BufferWritable() || newLength > Capacity() ? Content(start + length, oldLength - (start + length)) : std::u16string();
        const auto* const oldArray = Array();
        if (!CloneIfNeeded(newLength, GrowCapacity(newLength), false)) return;
        if (Array() != oldArray) Store(0, head);
        Store(start + added, tail);
        Store(start, units);
        SetLength(newLength);
    }
    void Replace(std::int32_t start, std::int32_t length, std::u16string_view units) { Replace(start, length, units, units.empty()); }

    void Replace(std::int32_t start, std::int32_t length, const char16_t* source, std::int32_t sourceStart, std::int32_t sourceLength) {
        if (!Writable()) return;
        const auto units = source == nullptr || sourceLength == 0 ? std::u16string() : ReadText(source + sourceStart, sourceLength, function);
        Replace(start, length, units, sourceLength == 0);
    }

    void Replace(std::int32_t start, std::int32_t length, const String& source, std::int32_t sourceStart, std::int32_t sourceLength) {
        source.PinIndices(sourceStart, sourceLength);
        Replace(start, length, source.Content(sourceStart, sourceLength));
    }

    void Reverse(std::int32_t start, std::int32_t length) {
        if (length <= 1 || !CloneIfNeeded()) return;
        PinIndices(start, length);
        if (length <= 1) return;
        auto units = Content(start, length);
        std::reverse(units.begin(), units.end());
        for (std::size_t index = 0; index + 1 < units.size(); ++index) {
            if (!U16_IS_TRAIL(units[index]) || !U16_IS_LEAD(units[index + 1])) continue;
            std::swap(units[index], units[index + 1]);
            ++index;
        }
        Store(start, units);
    }

    void Remove() {
        if (Bogus()) SetEmpty();
        else SetLength(0);
    }

    void Truncate(std::int32_t length) {
        if (Bogus() && length == 0) UnBogus();
        else if (static_cast<std::uint32_t>(length) < static_cast<std::uint32_t>(Length())) SetLength(length);
    }

    void CopyFields(String& source, bool sourceBecomesBogus) {
        const auto* const methods = object.methods;
        object = source.object;
        object.methods = methods;
        if (sourceBecomesBogus && !source.OnStack()) source.MarkBogus();
    }

    void CopyFrom(const String& source, bool fast = false) {
        if (self == source.self) return;
        if (source.Bogus()) return SetBogus();
        ReleaseArray();
        const auto length = source.Length();
        if (length == 0) return SetEmpty();
        const auto storage = source.Flags() & AllStorageFlags;
        if (storage == ShortString || storage == LongString || (storage == ReadonlyAlias && fast)) {
            if (storage == LongString) static_cast<void>(source.AddRef());
            const auto* const methods = object.methods;
            object = source.object;
            object.methods = methods;
        } else if ((storage == ReadonlyAlias || storage == WritableAlias) && Allocate(length)) {
            Store(0, source.Content());
            SetLength(length);
        } else {
            MarkBogus();
        }
    }

    void Alias(bool terminated, const char16_t* text, std::int32_t length) {
        ReleaseArray();
        if (length == -1) length = static_cast<std::int32_t>(ReadTerminated(text, function).size());
        SetFlags(ReadonlyAlias);
        SetArray(const_cast<char16_t*>(text), length, terminated ? length + 1 : length);
    }
    bool AliasIsInvalid(bool terminated, const char16_t* text, std::int32_t length) const {
        return length < -1 || (length == -1 && !terminated) || (length >= 0 && terminated && Get(text + length, function) != 0);
    }

    void Adopt(char16_t* buffer, std::int32_t length, std::int32_t capacity) {
        if (buffer == nullptr) {
            ReleaseArray();
            return SetEmpty();
        }
        if (length < -1 || capacity < 0 || length > capacity) return SetBogus();
        if (length == -1) length = TerminatedLength(buffer, capacity);
        ReleaseArray();
        SetFlags(WritableAlias);
        SetArray(buffer, length, capacity);
    }

    char16_t* OpenBuffer(std::int32_t minimum) {
        if (minimum < -1 || !CloneIfNeeded(minimum)) return nullptr;
        SetFlags(Flags() | OpenGetBuffer);
        SetLength(0);
        return Array();
    }

    void CloseBuffer(std::int32_t length) {
        if (!Open() || length < -1) return;
        const auto capacity = Capacity();
        if (length == -1) {
            const auto units = Content(0, capacity);
            length = static_cast<std::int32_t>((std::min)(units.find(u'\0'), units.size()));
        }
        SetLength((std::min)(length, capacity));
        SetFlags(Flags() & ~OpenGetBuffer);
    }

    const char16_t* TerminatedBuffer() {
        if (!Writable()) return nullptr;
        const auto length = Length();
        if (length < Capacity()) {
            if ((Flags() & BufferIsReadonly) != 0) {
                if (Get(object.heap.array + length, function) == 0) return Array();
            } else if ((Flags() & RefCounted) == 0 || RefCount() == 1) {
                Store(length, std::u16string_view(u"\0", 1));
                return Array();
            }
        }
        if (length == MaxLength || !CloneIfNeeded(length + 1)) return nullptr;
        Store(length, std::u16string_view(u"\0", 1));
        return Array();
    }

    void SetUtf8(const char* data, std::int32_t length) {
        UnBogus();
        if (OpenBuffer(length <= StackCapacity ? StackCapacity : static_cast<std::int32_t>(static_cast<std::uint32_t>(length) + 1u)) == nullptr || length < -1 || (data == nullptr && length != 0)) {
            CloseBuffer(0);
            return SetBogus();
        }
        const auto bytes = ReadText(data, length, function);
        std::u16string units(static_cast<std::size_t>(Capacity()), u'\0');
        std::int32_t written = 0;
        UErrorCode status = U_ZERO_ERROR;
        u_strFromUTF8WithSub(units.data(), Capacity(), &written, bytes.data(), static_cast<std::int32_t>(bytes.size()), Substitute, nullptr, &status);
        StoreTerminated(units, written);
        CloseBuffer(written);
        if (U_FAILURE(status)) SetBogus();
    }

    void SetUtf32(const std::int32_t* data, std::int32_t length) {
        if (length < -1 || (data == nullptr && length != 0)) return SetBogus();
        std::u32string points;
        if (length < 0) {
            while (const auto point = Get(data + points.size(), function)) points.push_back(static_cast<char32_t>(point));
        } else {
            points.resize(static_cast<std::size_t>(length));
            if (!GuestCopyIn_nid_no_patch(points.data(), data, points.size() * sizeof(char32_t))) GuestFault_nid_no_patch(function);
        }
        std::u16string units;
        for (const auto point : points) units += point <= 0x10ffff && !U_IS_SURROGATE(point) ? Units(point) : std::u16string(1, static_cast<char16_t>(Substitute));
        const auto written = static_cast<std::int32_t>(units.size());
        if (OpenBuffer(length <= StackCapacity ? StackCapacity : length + (length >> 4) + 4) != nullptr && written > Capacity()) {
            CloseBuffer(0);
            static_cast<void>(OpenBuffer(written + 1));
        }
        if (!Open()) return SetBogus();
        StoreTerminated(units, written);
        CloseBuffer(written);
    }

    void Fold(std::uint32_t options) {
        if (Length() == 0 || !Writable()) return;
        const auto old = Content();
        const auto oldLength = Length();
        const bool writable = BufferWritable();
        const auto fold = [&](std::uint32_t foldOptions, std::u16string& target, icu::Edits* edits, UErrorCode& status) {
            return icu::CaseMap::fold(foldOptions, old.data(), oldLength, target.data(), static_cast<std::int32_t>(target.size()), edits, status);
        };
        UErrorCode status = U_ZERO_ERROR;
        std::int32_t newLength = 0;
        if (writable ? oldLength <= 2 * StackCapacity : oldLength < StackCapacity) {
            if (!writable && !CloneIfNeeded(StackCapacity, StackCapacity, false)) return;
            std::u16string units(static_cast<std::size_t>(Capacity()), u'\0');
            newLength = fold(options, units, nullptr, status);
            if (U_SUCCESS(status)) {
                StoreTerminated(units, newLength);
                return SetLength(newLength);
            }
        } else {
            icu::Edits edits;
            std::u16string replacement(200, u'\0');
            static_cast<void>(fold(options | U_OMIT_UNCHANGED_TEXT, replacement, &edits, status));
            newLength = oldLength + edits.lengthDelta();
            if (U_SUCCESS(status)) {
                if (newLength > oldLength && !CloneIfNeeded(newLength, newLength)) return;
                for (auto change = edits.getCoarseChangesIterator(); change.next(status);) {
                    Replace(change.destinationIndex(), change.oldLength(), std::u16string_view(replacement).substr(static_cast<std::size_t>(change.replacementIndex()), static_cast<std::size_t>(change.newLength())));
                }
                if (U_FAILURE(status)) SetBogus();
                return;
            }
        }
        if (status != U_BUFFER_OVERFLOW_ERROR) return SetBogus();
        if (!CloneIfNeeded(newLength, newLength, false, true)) return;
        status = U_ZERO_ERROR;
        std::u16string units(static_cast<std::size_t>(Capacity()), u'\0');
        newLength = fold(options, units, nullptr, status);
        if (U_FAILURE(status)) return SetBogus();
        StoreTerminated(units, newLength);
        SetLength(newLength);
    }

    std::int32_t TerminatedLength(const char16_t* buffer, std::int32_t capacity) const {
        std::int32_t length = 0;
        while (length != capacity && Get(buffer + length, function) != 0) ++length;
        return length;
    }

    Icu::UnicodeString* const self;
    const char* const function;

private:
    void SetFlags(std::int32_t flags) { object.stack.flags = static_cast<std::int16_t>(flags); }
    void MarkBogus() {
        SetFlags(IsBogus);
        object.heap.array = nullptr;
        object.heap.capacity = 0;
    }
    void StoreTerminated(std::u16string_view units, std::int32_t length) {
        Store(0, units.substr(0, static_cast<std::size_t>(length)));
        if (length < Capacity()) Store(length, std::u16string_view(u"\0", 1));
    }
    static void Free(char16_t* array) { uprv_free_nid_postfix(reinterpret_cast<std::int32_t*>(array) - 1); }

    Icu::UnicodeString object;
};

const void* const* Methods() {
    const auto at = [](auto function) { return reinterpret_cast<const void*>(function); };
    static const std::array<const void*, 13> table{
        nullptr, nullptr,
        at(&_ZN6icu_6813UnicodeStringD1Ev_nid_postfix), at(&_ZN6icu_6813UnicodeStringD0Ev_nid_postfix),
        at(&_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix),
        at(&_ZNK6icu_6813UnicodeString14extractBetweenEiiRS0__nid_postfix),
        at(&_ZN6icu_6813UnicodeString20handleReplaceBetweenEiiRKS0__nid_postfix),
        at(&_ZN6icu_6813UnicodeString4copyEiii_nid_postfix),
        at(&_ZNK6icu_6813UnicodeString11hasMetaDataEv_nid_postfix),
        at(&_ZNK6icu_6813UnicodeString5cloneEv_nid_postfix),
        at(&_ZNK6icu_6813UnicodeString9getLengthEv_nid_postfix),
        at(&_ZNK6icu_6813UnicodeString9getCharAtEi_nid_postfix),
        at(&_ZNK6icu_6813UnicodeString11getChar32AtEi_nid_postfix)};
    return table.data() + 2;
}

template<typename Operation>
Icu::UnicodeString* Modify(Icu::UnicodeString* self, const char* function, Operation operation) {
    String string(self, function);
    operation(string);
    return string.Commit();
}

template<typename Operation>
Icu::UnicodeString* Create(void* self, const char* function, Operation operation) {
    auto string = String::Construct(self, function);
    operation(string);
    return string.Commit();
}

std::int8_t Compare(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength, const char* function) {
    const String string(self, function);
    if (string.Bogus()) return -1;
    string.PinIndices(start, length);
    if (text == nullptr) return length == 0 ? 0 : 1;
    text += textStart;
    if (textLength < 0) textLength = static_cast<std::int32_t>(ReadTerminated(text + textStart, function).size());
    return Sign(string.Content(start, length).compare(Read(text, textLength, function)));
}

std::int8_t Compare(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength, const char* function) {
    const String string(self, function), other(text, function);
    if (other.Bogus()) return string.Bogus() ? 0 : 1;
    if (string.Bogus()) return -1;
    string.PinIndices(start, length);
    other.PinIndices(textStart, textLength);
    return Sign(string.Content(start, length).compare(other.Content(textStart, textLength)));
}

std::int8_t CompareFolded(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::uint32_t options, const char* function) {
    const String string(self, function);
    if (string.Bogus()) return -1;
    string.PinIndices(start, length);
    const auto units = string.Content(start, length);
    const auto other = text == nullptr ? std::u16string() : ReadText(text + textStart, textLength, function);
    UErrorCode status = U_ZERO_ERROR;
    return Sign(u_strCaseCompare(units.data(), length, other.data(), static_cast<std::int32_t>(other.size()), options, &status));
}

bool Equal(const Icu::UnicodeString* self, const Icu::UnicodeString* text, const char* function) {
    const String string(self, function), other(text, function);
    if (string.Bogus() || other.Bogus()) return string.Bogus() && other.Bogus();
    return string.Length() == other.Length() && string.Content() == other.Content();
}

std::int32_t FindLastText(const Icu::UnicodeString* self, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::int32_t start, std::int32_t length, const char* function) {
    const String string(self, function);
    if (string.Bogus() || text == nullptr || textStart < 0 || textLength == 0) return -1;
    if (textLength < 0 && Get(text + textStart, function) == 0) return -1;
    string.PinIndices(start, length);
    if (textLength < -1) return start;
    const auto needle = ReadText(text + textStart, textLength, function);
    const auto units = string.Content(start, length);
    const auto* const match = u_strFindLast(units.data(), length, needle.data(), static_cast<std::int32_t>(needle.size()));
    return match == nullptr ? -1 : start + static_cast<std::int32_t>(match - units.data());
}

template<typename Find>
std::int32_t FindUnit(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char* function, Find find) {
    const String string(self, function);
    string.PinIndices(start, length);
    const auto units = string.Content(start, length);
    const auto* const match = find(units.data(), length);
    return match == nullptr ? -1 : start + static_cast<std::int32_t>(match - units.data());
}

std::int32_t ToUtf8(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char* target, std::int32_t capacity, const char* function) {
    const String string(self, function);
    string.PinIndices(start, length);
    if (capacity < 0 || (target == nullptr && capacity > 0)) return 0;
    const auto units = string.Content(start, length);
    auto bytes = Read(target, static_cast<std::int32_t>((std::min)(std::int64_t{capacity}, std::int64_t{length} * 3 + 1)), function);
    std::int32_t written = 0;
    UErrorCode status = U_ZERO_ERROR;
    u_strToUTF8WithSub(bytes.data(), static_cast<std::int32_t>(bytes.size()), &written, units.data(), length, Substitute, nullptr, &status);
    Write(target, std::string_view(bytes), function);
    return written;
}

struct SinkMethods {
    const void* destructors[2];
    void (APS5_VABI* append)(Icu::LocaleByteSink*, const char*, std::int32_t);
    char* (APS5_VABI* getAppendBuffer)(Icu::LocaleByteSink*, std::int32_t, std::int32_t, char*, std::int32_t, std::int32_t*);
    void (APS5_VABI* flush)(Icu::LocaleByteSink*);
};

std::int32_t Terminate(std::int32_t length, std::int32_t capacity, std::int32_t* status, const char* function) {
    if (length > capacity) Put(status, static_cast<std::int32_t>(U_BUFFER_OVERFLOW_ERROR), function);
    else if (length == capacity) Put(status, static_cast<std::int32_t>(U_STRING_NOT_TERMINATED_WARNING), function);
    else if (Get(status, function) == U_STRING_NOT_TERMINATED_WARNING) Put(status, static_cast<std::int32_t>(U_ZERO_ERROR), function);
    return length;
}

void FindAndReplace(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* oldText, std::int32_t oldStart, std::int32_t oldLength, const Icu::UnicodeString* newText, std::int32_t newStart, std::int32_t newLength, const char* function) {
    String string(self, function);
    const String oldString(oldText, function), newString(newText, function);
    if (string.Bogus() || oldString.Bogus() || newString.Bogus()) return;
    string.PinIndices(start, length);
    oldString.PinIndices(oldStart, oldLength);
    newString.PinIndices(newStart, newLength);
    if (oldLength == 0) return;
    while (length > 0 && length >= oldLength) {
        const auto units = string.Content(start, length);
        const auto needle = (oldText == self ? string : oldString).Content(oldStart, oldLength);
        const auto* const match = u_strFindFirst(units.data(), length, needle.data(), oldLength);
        if (match == nullptr) break;
        const auto position = start + static_cast<std::int32_t>(match - units.data());
        if (newText == self) string.Replace(position, oldLength, string, newStart, newLength);
        else string.Replace(position, oldLength, newString, newStart, newLength);
        if (string.Bogus()) break;
        length -= position + oldLength - start;
        start = position + newLength;
    }
    static_cast<void>(string.Commit());
}

void Extract(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, Icu::UnicodeString* target, const char* function) {
    const String string(self, function);
    Modify(target, function, [&](String& result) { result.Replace(0, result.Length(), string, start, length); });
}

void Extract(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char16_t* target, std::int32_t targetStart, const char* function) {
    const String string(self, function);
    string.PinIndices(start, length);
    if (length > 0) Write(target + targetStart, std::u16string_view(string.Content(start, length)), function);
}

void ConstructFilled(void* self, std::int32_t capacity, std::int32_t codePoint, std::int32_t count, const char* function) {
    Create(self, function, [&](String& string) {
        const auto units = Units(static_cast<char32_t>(codePoint));
        if (count <= 0 || units.empty() || (units.size() == 2 && count > MaxLength / 2)) return static_cast<void>(string.Allocate(capacity));
        const auto length = count * static_cast<std::int32_t>(units.size());
        if (!string.Allocate((std::max)(capacity, length))) return;
        std::u16string content;
        content.reserve(static_cast<std::size_t>(length));
        for (std::int32_t index = 0; index < count; ++index) content += units;
        string.Store(0, content);
        string.SetLength(length);
    });
}

void ConstructAlias(void* self, std::int8_t terminated, const char16_t* const* pointer, std::int32_t length, const char* function) {
    const auto* const text = Get(pointer, function);
    Create(self, function, [&](String& string) {
        if (text == nullptr) return;
        if (string.AliasIsInvalid(terminated != 0, text, length)) return string.SetBogus();
        string.Alias(terminated != 0, text, length);
    });
}

void ConstructInvariant(void* self, const char* source, std::int32_t length, const char* function) {
    Create(self, function, [&](String& string) {
        if (source == nullptr) return;
        const auto bytes = ReadText(source, length, function);
        length = static_cast<std::int32_t>(bytes.size());
        if (!string.CloneIfNeeded(length, length, false)) return string.SetBogus();
        std::u16string units(bytes.size(), u'\0');
        u_charsToUChars(bytes.data(), units.data(), length);
        string.Store(0, units);
        string.SetLength(length);
    });
}

void ConstructUtf8(void* self, const char* source, std::int32_t length, bool wholeString, const char* function) {
    Create(self, function, [&](String& string) {
        if (source == nullptr || (!wholeString && (length == 0 || length < -1))) return;
        if (length < 0) length = static_cast<std::int32_t>(ReadTerminated(source, function).size());
        string.SetUtf8(source, length);
    });
}

void ConstructSection(void* self, const Icu::UnicodeString* source, std::int32_t start, const char* function) {
    const String other(source, function);
    other.PinIndex(start);
    Create(self, function, [&](String& string) { string.Replace(0, 0, other, start, other.Length() - start); });
}

void ConstructSection(void* self, const Icu::UnicodeString* source, std::int32_t start, std::int32_t length, const char* function) {
    const String other(source, function);
    Create(self, function, [&](String& string) { string.Replace(0, 0, other, start, length); });
}

void MoveFields(Icu::UnicodeString* self, Icu::UnicodeString* source, bool construct, bool release, bool sourceBecomesBogus, const char* function) {
    String other(source, function);
    auto string = construct ? String::Construct(self, function) : String(self, function);
    if (release) string.ReleaseArray();
    string.CopyFields(other, sourceBecomesBogus);
    static_cast<void>(string.Commit());
    if (sourceBecomesBogus) static_cast<void>(other.Commit());
}

}

extern "C" {

std::int8_t APS5_VABI _ZN6icu_6813UnicodeString10padLeadingEiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t targetLength, char16_t unit) {
    String string(self, __func__);
    const auto oldLength = string.Length();
    if (oldLength >= targetLength) return 0;
    const bool grown = string.CloneIfNeeded(targetLength);
    if (grown) {
        const auto content = std::u16string(static_cast<std::size_t>(targetLength - oldLength), unit) + string.Content();
        string.Store(0, content);
        string.SetLength(targetLength);
    }
    static_cast<void>(string.Commit());
    return grown ? 1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_6813UnicodeString11padTrailingEiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t targetLength, char16_t unit) {
    String string(self, __func__);
    const auto oldLength = string.Length();
    if (oldLength >= targetLength) return 0;
    const bool grown = string.CloneIfNeeded(targetLength);
    if (grown) {
        string.Store(oldLength, std::u16string(static_cast<std::size_t>(targetLength - oldLength), unit));
        string.SetLength(targetLength);
    }
    static_cast<void>(string.Commit());
    return grown ? 1 : 0;
}

void APS5_VABI _ZN6icu_6813UnicodeString10setToBogusEv_nid_postfix(Icu::UnicodeString* self) {
    Modify(self, __func__, [](String& string) { string.SetBogus(); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString12fastCopyFromERKS0__nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text) {
    return Modify(self, __func__, [&](String& string) { string.CopyFrom(String(text, string.function), true); });
}

void APS5_VABI _ZN6icu_6813UnicodeString12releaseArrayEv_nid_postfix(Icu::UnicodeString* self) {
    String(self, __func__).ReleaseArray();
}

char16_t* APS5_VABI _ZN6icu_6813UnicodeString13getArrayStartEv_nid_postfix(Icu::UnicodeString* self) {
    return String(self, __func__).Array();
}

void APS5_VABI _ZN6icu_6813UnicodeString13releaseBufferEi_nid_postfix(Icu::UnicodeString* self, std::int32_t length) {
    Modify(self, __func__, [&](String& string) { string.CloseBuffer(length); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString13removeBetweenEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, limit - start, std::u16string_view()); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString13retainBetweenEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit) {
    return Modify(self, __func__, [&](String& string) {
        string.Truncate(limit);
        string.Replace(0, start, std::u16string_view());
    });
}

void APS5_VABI _ZN6icu_6813UnicodeString14copyFieldsFromERS0_a_nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source, std::int8_t sourceBecomesBogus) {
    MoveFields(self, source, false, false, sourceBecomesBogus != 0, __func__);
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString14findAndReplaceERKS0_S2__nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* oldText, const Icu::UnicodeString* newText) {
    FindAndReplace(self, 0, String(self, __func__).Length(), oldText, 0, String(oldText, __func__).Length(), newText, 0, String(newText, __func__).Length(), __func__);
    return self;
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString14findAndReplaceEiiRKS0_iiS2_ii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* oldText, std::int32_t oldStart, std::int32_t oldLength, const Icu::UnicodeString* newText, std::int32_t newStart, std::int32_t newLength) {
    FindAndReplace(self, start, length, oldText, oldStart, oldLength, newText, newStart, newLength, __func__);
    return self;
}

const char16_t* APS5_VABI _ZN6icu_6813UnicodeString19getTerminatedBufferEv_nid_postfix(Icu::UnicodeString* self) {
    String string(self, __func__);
    const auto* const buffer = string.TerminatedBuffer();
    static_cast<void>(string.Commit());
    return buffer;
}

void APS5_VABI _ZN6icu_6813UnicodeString20handleReplaceBetweenEiiRKS0__nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit, const Icu::UnicodeString* text) {
    Modify(self, __func__, [&](String& string) { const String other(text, string.function); string.Replace(start, limit - start, other, 0, other.Length()); });
}

void APS5_VABI _ZN6icu_6813UnicodeString4copyEiii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit, std::int32_t destination) {
    if (limit <= start) return;
    Modify(self, __func__, [&](String& string) {
        auto first = start, last = limit;
        string.PinIndex(first);
        string.PinIndex(last);
        auto units = string.Content(first, last - first);
        units.resize(static_cast<std::size_t>(limit - start));
        string.Replace(destination, 0, units);
    });
}

void APS5_VABI _ZN6icu_6813UnicodeString4swapERS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* other) {
    String left(self, __func__), right(other, __func__);
    const auto before = left;
    auto previous = before;
    left.CopyFields(right, false);
    right.CopyFields(previous, false);
    static_cast<void>(left.Commit());
    static_cast<void>(right.Commit());
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString5setToEDs_nid_postfix(Icu::UnicodeString* self, char16_t unit) {
    return Modify(self, __func__, [&](String& string) { string.UnBogus(); string.Replace(0, string.Length(), std::u16string_view(&unit, 1)); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString5setToEPDsii_nid_postfix(Icu::UnicodeString* self, char16_t* buffer, std::int32_t length, std::int32_t capacity) {
    return Modify(self, __func__, [&](String& string) { if (!string.Open()) string.Adopt(buffer, length, capacity); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString5setToEaNS_14ConstChar16PtrEi_nid_postfix(Icu::UnicodeString* self, std::int8_t terminated, const char16_t* const* pointer, std::int32_t length) {
    return Modify(self, __func__, [&](String& string) {
        if (string.Open()) return;
        const auto* const text = Get(pointer, string.function);
        if (text == nullptr) {
            string.ReleaseArray();
            return string.SetEmpty();
        }
        if (string.AliasIsInvalid(terminated != 0, text, length)) return string.SetBogus();
        string.Alias(terminated != 0, text, length);
    });
}

void APS5_VABI _ZN6icu_6813UnicodeString6addRefEv_nid_postfix(Icu::UnicodeString* self) {
    static_cast<void>(String(self, __func__).AddRef());
}

std::int32_t APS5_VABI _ZN6icu_6813UnicodeString9removeRefEv_nid_postfix(Icu::UnicodeString* self) {
    return String(self, __func__).RemoveRef();
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6appendEDs_nid_postfix(Icu::UnicodeString* self, char16_t unit) {
    return Modify(self, __func__, [&](String& string) { string.Append(std::u16string_view(&unit, 1)); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringpLEDs_nid_postfix(Icu::UnicodeString* self, char16_t unit) {
    return Modify(self, __func__, [&](String& string) { string.Append(std::u16string_view(&unit, 1)); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6appendEi_nid_postfix(Icu::UnicodeString* self, std::int32_t codePoint) {
    return Modify(self, __func__, [&](String& string) { string.Append(Units(static_cast<char32_t>(codePoint))); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringpLEi_nid_postfix(Icu::UnicodeString* self, std::int32_t codePoint) {
    return Modify(self, __func__, [&](String& string) { string.Append(Units(static_cast<char32_t>(codePoint))); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6appendERKS0_ii_nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength) {
    return Modify(self, __func__, [&](String& string) { string.Append(String(text, string.function), textStart, textLength); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8doAppendERKS0_ii_nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength) {
    return Modify(self, __func__, [&](String& string) { string.Append(String(text, string.function), textStart, textLength); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8doAppendEPKDsii_nid_postfix(Icu::UnicodeString* self, const char16_t* text, std::int32_t textStart, std::int32_t textLength) {
    return Modify(self, __func__, [&](String& string) { string.Append(text, textStart, textLength); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6insertEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t codePoint) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, 0, Units(static_cast<char32_t>(codePoint))); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6removeEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length) {
    return Modify(self, __func__, [&](String& string) { if (start <= 0 && length == MaxLength) string.Remove(); else string.Replace(start, length, std::u16string_view()); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6removeEv_nid_postfix(Icu::UnicodeString* self) {
    return Modify(self, __func__, [](String& string) { string.Remove(); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char16_t unit) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, length, std::u16string_view(&unit, 1)); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, std::int32_t codePoint) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, length, Units(static_cast<char32_t>(codePoint))); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiRKS0__nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text) {
    return Modify(self, __func__, [&](String& string) { const String other(text, string.function); string.Replace(start, length, other, 0, other.Length()); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiPKDsii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, length, text, textStart, textLength); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9doReplaceEiiPKDsii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, length, text, textStart, textLength); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiRKS0_ii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, length, String(text, string.function), textStart, textLength); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9doReplaceEiiRKS0_ii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength) {
    return Modify(self, __func__, [&](String& string) { string.Replace(start, length, String(text, string.function), textStart, textLength); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7reverseEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length) {
    return Modify(self, __func__, [&](String& string) { string.Reverse(start, length); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9doReverseEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length) {
    return Modify(self, __func__, [&](String& string) { string.Reverse(start, length); });
}

void APS5_VABI _ZN6icu_6813UnicodeString7unBogusEv_nid_postfix(Icu::UnicodeString* self) {
    Modify(self, __func__, [](String& string) { string.UnBogus(); });
}

std::int8_t APS5_VABI _ZN6icu_6813UnicodeString8allocateEi_nid_postfix(Icu::UnicodeString* self, std::int32_t capacity) {
    String string(self, __func__);
    const bool allocated = string.Allocate(capacity);
    static_cast<void>(string.Commit());
    return allocated ? 1 : 0;
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8copyFromERKS0_a_nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int8_t fast) {
    return Modify(self, __func__, [&](String& string) { string.CopyFrom(String(text, string.function), fast != 0); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringaSERKS0__nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text) {
    return Modify(self, __func__, [&](String& string) { string.CopyFrom(String(text, string.function)); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringaSEOS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source) {
    MoveFields(self, source, false, true, true, __func__);
    return self;
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(Icu::UnicodeString* self, std::uint32_t options) {
    return Modify(self, __func__, [&](String& string) { string.Fold(options); });
}

void* APS5_VABI _ZN6icu_6813UnicodeString8fromUTF8ENS_11StringPieceE_nid_postfix(void* result, Icu::StringPiece text) {
    return Create(result, __func__, [&](String& string) { string.SetUtf8(text.data, text.length); });
}

void* APS5_VABI _ZN6icu_6813UnicodeString9fromUTF32EPKii_nid_postfix(void* result, const std::int32_t* text, std::int32_t length) {
    return Create(result, __func__, [&](String& string) { string.SetUtf32(text, length); });
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9setToUTF8ENS_11StringPieceE_nid_postfix(Icu::UnicodeString* self, Icu::StringPiece text) {
    return Modify(self, __func__, [&](String& string) { string.SetUtf8(text.data, text.length); });
}

void APS5_VABI _ZN6icu_6813UnicodeString8setArrayEPDsii_nid_postfix(Icu::UnicodeString* self, char16_t* array, std::int32_t length, std::int32_t capacity) {
    Modify(self, __func__, [&](String& string) { string.SetArray(array, length, capacity); });
}

char16_t* APS5_VABI _ZN6icu_6813UnicodeString9getBufferEi_nid_postfix(Icu::UnicodeString* self, std::int32_t minimumCapacity) {
    String string(self, __func__);
    auto* const buffer = string.OpenBuffer(minimumCapacity);
    static_cast<void>(string.Commit());
    return buffer;
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9setCharAtEiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t offset, char16_t unit) {
    return Modify(self, __func__, [&](String& string) {
        const auto length = string.Length();
        if (string.CloneIfNeeded() && length > 0) string.Store(std::clamp(offset, 0, length - 1), std::u16string_view(&unit, 1));
    });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t) {
    static_cast<void>(String::Construct(self, __func__).Commit());
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t) {
    static_cast<void>(String::Construct(self, __func__).Commit());
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(void* self) {
    static_cast<void>(String::Construct(self, __func__).Commit());
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EDn_nid_postfix(void* self, std::nullptr_t) {
    static_cast<void>(String::Construct(self, __func__).Commit());
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EDnii_nid_postfix(void* self, std::nullptr_t, std::int32_t, std::int32_t) {
    static_cast<void>(String::Construct(self, __func__).Commit());
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EDs_nid_postfix(void* self, char16_t unit) {
    Create(self, __func__, [&](String& string) { string.Append(std::u16string_view(&unit, 1)); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1Ei_nid_postfix(void* self, std::int32_t codePoint) {
    Create(self, __func__, [&](String& string) { string.Append(Units(static_cast<char32_t>(codePoint))); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1Eiii_nid_postfix(void* self, std::int32_t capacity, std::int32_t codePoint, std::int32_t count) {
    ConstructFilled(self, capacity, codePoint, count, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EOS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source) {
    MoveFields(self, source, true, false, true, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPDsii_nid_postfix(void* self, char16_t* buffer, std::int32_t length, std::int32_t capacity) {
    Create(self, __func__, [&](String& string) { string.Adopt(buffer, length, capacity); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKDs_nid_postfix(void* self, const char16_t* text) {
    Create(self, __func__, [&](String& string) { string.Append(text, 0, -1); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKDsi_nid_postfix(void* self, const char16_t* text, std::int32_t length) {
    Create(self, __func__, [&](String& string) { string.Append(text, 0, length); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKc_nid_postfix(void* self, const char* text) {
    ConstructUtf8(self, text, -1, true, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKci_nid_postfix(void* self, const char* text, std::int32_t length) {
    ConstructUtf8(self, text, length, false, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKciNS0_10EInvariantE_nid_postfix(void* self, const char* text, std::int32_t length, std::int32_t) {
    ConstructInvariant(self, text, length, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1ERKS0__nid_postfix(void* self, const Icu::UnicodeString* text) {
    Create(self, __func__, [&](String& string) { string.CopyFrom(String(text, string.function)); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1ERKS0_i_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start) {
    ConstructSection(self, text, start, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1ERKS0_ii_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start, std::int32_t length) {
    ConstructSection(self, text, start, length, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EaNS_14ConstChar16PtrEi_nid_postfix(void* self, std::int8_t terminated, const char16_t* const* text, std::int32_t length) {
    ConstructAlias(self, terminated, text, length, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EDs_nid_postfix(void* self, char16_t unit) {
    Create(self, __func__, [&](String& string) { string.Append(std::u16string_view(&unit, 1)); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2Ei_nid_postfix(void* self, std::int32_t codePoint) {
    Create(self, __func__, [&](String& string) { string.Append(Units(static_cast<char32_t>(codePoint))); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2Eiii_nid_postfix(void* self, std::int32_t capacity, std::int32_t codePoint, std::int32_t count) {
    ConstructFilled(self, capacity, codePoint, count, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EOS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source) {
    MoveFields(self, source, true, false, true, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EPDsii_nid_postfix(void* self, char16_t* buffer, std::int32_t length, std::int32_t capacity) {
    Create(self, __func__, [&](String& string) { string.Adopt(buffer, length, capacity); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKDs_nid_postfix(void* self, const char16_t* text) {
    Create(self, __func__, [&](String& string) { string.Append(text, 0, -1); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKDsi_nid_postfix(void* self, const char16_t* text, std::int32_t length) {
    Create(self, __func__, [&](String& string) { string.Append(text, 0, length); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKc_nid_postfix(void* self, const char* text) {
    ConstructUtf8(self, text, -1, true, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKci_nid_postfix(void* self, const char* text, std::int32_t length) {
    ConstructUtf8(self, text, length, false, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKciNS0_10EInvariantE_nid_postfix(void* self, const char* text, std::int32_t length, std::int32_t) {
    ConstructInvariant(self, text, length, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2ERKS0__nid_postfix(void* self, const Icu::UnicodeString* text) {
    Create(self, __func__, [&](String& string) { string.CopyFrom(String(text, string.function)); });
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2ERKS0_i_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start) {
    ConstructSection(self, text, start, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2ERKS0_ii_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start, std::int32_t length) {
    ConstructSection(self, text, start, length, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EaNS_14ConstChar16PtrEi_nid_postfix(void* self, std::int8_t terminated, const char16_t* const* text, std::int32_t length) {
    ConstructAlias(self, terminated, text, length, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(void* self, std::uint16_t* buffer, std::int32_t length, std::int32_t capacity) {
    Create(self, __func__, [&](String& string) { string.Adopt(reinterpret_cast<char16_t*>(buffer), length, capacity); });
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString10doHashCodeEv_nid_postfix(const Icu::UnicodeString* self) {
    const auto content = String(self, __func__).Content();
    return icu::UnicodeString(false, content.data(), static_cast<std::int32_t>(content.size())).hashCode();
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString10isWritableEv_nid_postfix(const Icu::UnicodeString* self) {
    return String(self, __func__).Writable() ? 1 : 0;
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString16isBufferWritableEv_nid_postfix(const Icu::UnicodeString* self) {
    return String(self, __func__).BufferWritable() ? 1 : 0;
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString11hasMetaDataEv_nid_postfix(const Icu::UnicodeString*) {
    return 0;
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString8refCountEv_nid_postfix(const Icu::UnicodeString* self) {
    return String(self, __func__).RefCount();
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString10unescapeAtERi_nid_postfix(const Icu::UnicodeString* self, std::int32_t* offset) {
    const auto content = String(self, __func__).Content();
    auto position = Get(offset, __func__);
    const auto codePoint = icu::UnicodeString(false, content.data(), static_cast<std::int32_t>(content.size())).unescapeAt(position);
    Put(offset, position, __func__);
    return codePoint;
}

void* APS5_VABI _ZNK6icu_6813UnicodeString8unescapeEv_nid_postfix(void* result, const Icu::UnicodeString* self) {
    const auto content = String(self, __func__).Content();
    const auto length = static_cast<std::int32_t>(content.size());
    const auto unescaped = icu::UnicodeString(false, content.data(), length).unescape();
    return Create(result, __func__, [&](String& string) {
        if (string.Allocate(length)) string.Append(std::u16string_view(unescaped.getBuffer(), static_cast<std::size_t>(unescaped.length())));
    });
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::uint32_t options) {
    return CompareFolded(self, start, length, text, textStart, textLength, options, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::uint32_t options) {
    return CompareFolded(self, start, length, text, textStart, textLength, options, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEPKDsiiii_nid_postfix(const Icu::UnicodeString* self, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::int32_t start, std::int32_t length) {
    return FindLastText(self, text, textStart, textLength, start, length, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7indexOfEDs_nid_postfix(const Icu::UnicodeString* self, char16_t unit) {
    return FindUnit(self, 0, MaxLength, __func__, [&](const char16_t* units, std::int32_t count) { return u_memchr(units, unit, count); });
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString13doLastIndexOfEDsii_nid_postfix(const Icu::UnicodeString* self, char16_t unit, std::int32_t start, std::int32_t length) {
    return FindUnit(self, start, length, __func__, [&](const char16_t* units, std::int32_t count) { return u_memrchr(units, unit, count); });
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString13doLastIndexOfEiii_nid_postfix(const Icu::UnicodeString* self, std::int32_t codePoint, std::int32_t start, std::int32_t length) {
    return FindUnit(self, start, length, __func__, [&](const char16_t* units, std::int32_t count) { return u_memrchr32(units, codePoint, count); });
}

void* APS5_VABI _ZNK6icu_6813UnicodeString13tempSubStringEii_nid_postfix(void* result, const Icu::UnicodeString* self, std::int32_t start, std::int32_t length) {
    const String source(self, __func__);
    source.PinIndices(start, length);
    const auto* const buffer = source.Buffer();
    return Create(result, __func__, [&](String& string) {
        if (buffer == nullptr) string.SetBogus();
        else string.Alias(false, buffer + start, length);
    });
}

void APS5_VABI _ZNK6icu_6813UnicodeString14extractBetweenEiiRS0__nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t limit, Icu::UnicodeString* target) {
    const String string(self, __func__);
    string.PinIndex(start);
    string.PinIndex(limit);
    Extract(self, start, limit - start, target, __func__);
}

void APS5_VABI _ZNK6icu_6813UnicodeString7extractEiiRS0__nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, Icu::UnicodeString* target) {
    Extract(self, start, length, target, __func__);
}

void APS5_VABI _ZNK6icu_6813UnicodeString9doExtractEiiPDsi_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char16_t* target, std::int32_t targetStart) {
    Extract(self, start, length, target, targetStart, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString23doCompareCodePointOrderEiiPKDsii_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength) {
    const String string(self, __func__);
    if (string.Bogus()) return -1;
    string.PinIndices(start, length);
    const auto units = string.Content(start, length);
    const auto other = text == nullptr ? std::u16string() : ReadText(text + textStart, textLength, __func__);
    return Sign(u_strCompare(units.data(), length, other.data(), static_cast<std::int32_t>(other.size()), true));
}

void* APS5_VABI _ZNK6icu_6813UnicodeString5cloneEv_nid_postfix(const Icu::UnicodeString* self) {
    auto* const memory = _ZN6icu_687UMemorynwEm_nid_postfix(sizeof(Icu::UnicodeString));
    if (memory == nullptr) return nullptr;
    return Create(memory, __func__, [&](String& string) { string.CopyFrom(String(self, string.function)); });
}

void APS5_VABI _ZNK6icu_6813UnicodeString6toUTF8ERNS_8ByteSinkE_nid_postfix(const Icu::UnicodeString* self, Icu::LocaleByteSink* sink) {
    const auto units = String(self, __func__).Content();
    if (units.empty()) return;
    const auto length = static_cast<std::int32_t>(units.size());
    std::string bytes;
    icu::UnicodeString(false, units.data(), length).toUTF8String(bytes);
    const auto size = static_cast<std::int32_t>(bytes.size());
    const auto methods = Get(Get(reinterpret_cast<const SinkMethods* const*>(sink), __func__), __func__);
    if (methods.getAppendBuffer == nullptr || methods.append == nullptr || methods.flush == nullptr) GuestFault_nid_no_patch(__func__);
    std::array<char, 1024> scratch;
    std::int32_t capacity = static_cast<std::int32_t>(scratch.size());
    auto* const buffer = methods.getAppendBuffer(sink, (std::min)(length, capacity), static_cast<std::int32_t>(3u * static_cast<std::uint32_t>(length)), scratch.data(), capacity, &capacity);
    const bool fits = size <= capacity;
    if (fits) Write(buffer, std::string_view(bytes), __func__);
    methods.append(sink, fits ? buffer : bytes.data(), size);
    methods.flush(sink);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString6toUTF8EiiPci_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char* target, std::int32_t capacity) {
    return ToUtf8(self, start, length, target, capacity, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7extractEiiPcj_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char* target, std::uint32_t capacity) {
    if (capacity > 0 && target == nullptr) return 0;
    return ToUtf8(self, start, length, target, static_cast<std::int32_t>((std::min)(capacity, static_cast<std::uint32_t>(MaxLength))), __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7toUTF32EPiiR10UErrorCode_nid_postfix(const Icu::UnicodeString* self, std::int32_t* target, std::int32_t capacity, std::int32_t* status) {
    if (Get(status, __func__) > 0) return 0;
    if (capacity < 0 || (target == nullptr && capacity > 0)) {
        Put(status, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return 0;
    }
    const auto units = String(self, __func__).Content();
    std::u32string points;
    for (std::int32_t offset = 0; offset < static_cast<std::int32_t>(units.size());) {
        char32_t point;
        U16_NEXT(units.data(), offset, static_cast<std::int32_t>(units.size()), point);
        points.push_back(U_IS_SURROGATE(point) ? Substitute : point);
    }
    const auto length = static_cast<std::int32_t>(points.size());
    if (length < capacity) points.push_back(U'\0');
    const auto written = (std::min)(static_cast<std::size_t>(capacity), points.size());
    if (!GuestCopyOut_nid_no_patch(target, points.data(), written * sizeof(char32_t))) GuestFault_nid_no_patch(__func__);
    return Terminate(length, capacity, status, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7extractENS_9Char16PtrEiR10UErrorCode_nid_postfix(const Icu::UnicodeString* self, char16_t* const* pointer, std::int32_t capacity, std::int32_t* status) {
    const String string(self, __func__);
    const auto length = string.Length();
    if (Get(status, __func__) > 0) return length;
    auto* const target = Get(pointer, __func__);
    if (string.Bogus() || capacity < 0 || (capacity > 0 && target == nullptr)) {
        Put(status, static_cast<std::int32_t>(U_ILLEGAL_ARGUMENT_ERROR), __func__);
        return length;
    }
    if (length > 0 && length <= capacity && string.Array() != target) Write(target, std::u16string_view(string.Content()), __func__);
    if (length < capacity) Put(target + length, u'\0', __func__);
    return Terminate(length, capacity, status, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7extractEiiPciNS0_10EInvariantE_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char* target, std::int32_t capacity, std::int32_t) {
    if (capacity < 0 || (capacity > 0 && target == nullptr)) return 0;
    const String string(self, __func__);
    string.PinIndices(start, length);
    if (length > capacity) return length;
    const auto units = string.Content(start, length);
    std::string bytes(units.size(), '\0');
    u_UCharsToChars(units.data(), bytes.data(), length);
    if (length < capacity) bytes.push_back('\0');
    Write(target, std::string_view(bytes), __func__);
    return length;
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareENS_14ConstChar16PtrEi_nid_postfix(const Icu::UnicodeString* self, const char16_t* const* text, std::int32_t textLength) {
    return Compare(self, 0, MaxLength, Get(text, __func__), 0, textLength, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text) {
    return Compare(self, start, length, text, 0, MaxLength, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength) {
    return Compare(self, start, length, text, textStart, textLength, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString9doCompareEiiPKDsii_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength) {
    return Compare(self, start, length, text, textStart, textLength, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8doEqualsERKS0_i_nid_postfix(const Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int32_t length) {
    return String(self, __func__).Content(0, length) == String(text, __func__).Content(0, length) ? 1 : 0;
}

void APS5_VABI _ZNK6icu_6813UnicodeString8pinIndexERi_nid_postfix(const Icu::UnicodeString* self, std::int32_t* index) {
    auto value = Get(index, __func__);
    String(self, __func__).PinIndex(value);
    Put(index, value, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeStringeqERKS0__nid_postfix(const Icu::UnicodeString* self, const Icu::UnicodeString* text) {
    return Equal(self, text, __func__) ? 1 : 0;
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(const Icu::UnicodeString* self, const Icu::UnicodeString* text) {
    return Equal(self, text, __func__) ? 0 : 1;
}

std::int8_t APS5_VABI _ZN6icu_6813UnicodeString18cloneArrayIfNeededEiiaPPia_nid_postfix(Icu::UnicodeString* self, std::int32_t newCapacity, std::int32_t growCapacity, std::int8_t copyContent, std::int32_t** bufferToDelete, std::int8_t forceClone) {
    String string(self, __func__);
    char16_t* unused = nullptr;
    const bool ready = string.CloneIfNeeded(newCapacity, growCapacity, copyContent != 0, forceClone != 0, bufferToDelete == nullptr ? nullptr : &unused);
    static_cast<void>(string.Commit());
    if (unused != nullptr) Put(bufferToDelete, reinterpret_cast<std::int32_t*>(unused) - 1, __func__);
    return ready ? 1 : 0;
}

}
