// Derived from icu4c/source/common/normalizer2impl.h, normalizer2impl.cpp, unistr.cpp, and normlzr.cpp@049e0d6a420629ac7db77256987d083a563287b5
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/normalizer2impl.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/normlzr.cpp
//
// normalizer2impl.h / normalizer2impl.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.
//
// unistr.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.
//
// normlzr.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (c) 1996-2012, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/NormalizationObjects.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libc/include/General.hpp"
#include "normalizer2impl.h"
#include "uprops.h"
#include "unicode/normalizer2.h"
#include "unicode/unistr.h"
#include "unicode/unorm.h"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

U_NAMESPACE_BEGIN
class LcccContext {
public:
    static const std::uint8_t* DecomposeShort8(const icu::Normalizer2Impl& impl, const std::uint8_t* src,
                                               const std::uint8_t* limit, std::int8_t stopAtCompBoundary,
                                               UBool onlyContiguous, icu::ReorderingBuffer& buffer,
                                               UErrorCode& errorCode) {
        const auto stopAt = stopAtCompBoundary ? icu::Normalizer2Impl::STOP_AT_COMP_BOUNDARY
                                               : icu::Normalizer2Impl::STOP_AT_LIMIT;
        return impl.decomposeShort(src, limit, stopAt, onlyContiguous, buffer, errorCode);
    }
};
U_NAMESPACE_END

namespace {

template <typename TTag, typename TTag::Type Member>
struct Expose {
    friend typename TTag::Type Get(TTag) {
        return Member;
    }
};

struct RbStart {
    using Type = char16_t* icu::ReorderingBuffer::*;
    friend Type Get(RbStart);
};

struct RbReorderStart {
    using Type = char16_t* icu::ReorderingBuffer::*;
    friend Type Get(RbReorderStart);
};

struct RbLimit {
    using Type = char16_t* icu::ReorderingBuffer::*;
    friend Type Get(RbLimit);
};

struct RbRemainingCapacity {
    using Type = std::int32_t icu::ReorderingBuffer::*;
    friend Type Get(RbRemainingCapacity);
};

struct RbLastCC {
    using Type = std::uint8_t icu::ReorderingBuffer::*;
    friend Type Get(RbLastCC);
};

struct RbCodePointStart {
    using Type = char16_t* icu::ReorderingBuffer::*;
    friend Type Get(RbCodePointStart);
};

struct RbCodePointLimit {
    using Type = char16_t* icu::ReorderingBuffer::*;
    friend Type Get(RbCodePointLimit);
};

struct RbAppendSupplementary {
    using Type = UBool (icu::ReorderingBuffer::*)(UChar32, std::uint8_t, UErrorCode&);
    friend Type Get(RbAppendSupplementary);
};

struct RbInsert {
    using Type = void (icu::ReorderingBuffer::*)(UChar32, std::uint8_t);
    friend Type Get(RbInsert);
};

struct RbSkipPrevious {
    using Type = void (icu::ReorderingBuffer::*)();
    friend Type Get(RbSkipPrevious);
};

struct RbPreviousCC {
    using Type = std::uint8_t (icu::ReorderingBuffer::*)();
    friend Type Get(RbPreviousCC);
};

struct ImplDecomposeShort16 {
    using Type = const char16_t* (icu::Normalizer2Impl::*)(const char16_t*, const char16_t*, UBool, UBool,
                                                           icu::ReorderingBuffer&, UErrorCode&) const;
    friend Type Get(ImplDecomposeShort16);
};

struct ImplDecomposeShort8 {
    using Type = const std::uint8_t* (*)(const icu::Normalizer2Impl&, const std::uint8_t*, const std::uint8_t*,
                                         std::int8_t, UBool, icu::ReorderingBuffer&, UErrorCode&);
    friend Type Get(ImplDecomposeShort8) {
        return &icu::LcccContext::DecomposeShort8;
    }
};

struct ImplDecomposeChar {
    using Type = UBool (icu::Normalizer2Impl::*)(UChar32, std::uint16_t, icu::ReorderingBuffer&, UErrorCode&) const;
    friend Type Get(ImplDecomposeChar);
};

struct ImplRecompose {
    using Type = void (icu::Normalizer2Impl::*)(icu::ReorderingBuffer&, std::int32_t, UBool) const;
    friend Type Get(ImplRecompose);
};

struct ImplCopyLowPrefix {
    using Type = const char16_t* (icu::Normalizer2Impl::*)(const char16_t*, UChar32, icu::ReorderingBuffer*,
                                                           UErrorCode&) const;
    friend Type Get(ImplCopyLowPrefix);
};

struct ImplGetCanonValue {
    using Type = std::int32_t (icu::Normalizer2Impl::*)(UChar32) const;
    friend Type Get(ImplGetCanonValue);
};

template struct Expose<RbStart, &icu::ReorderingBuffer::start>;
template struct Expose<RbReorderStart, &icu::ReorderingBuffer::reorderStart>;
template struct Expose<RbLimit, &icu::ReorderingBuffer::limit>;
template struct Expose<RbRemainingCapacity, &icu::ReorderingBuffer::remainingCapacity>;
template struct Expose<RbLastCC, &icu::ReorderingBuffer::lastCC>;
template struct Expose<RbCodePointStart, &icu::ReorderingBuffer::codePointStart>;
template struct Expose<RbCodePointLimit, &icu::ReorderingBuffer::codePointLimit>;
template struct Expose<RbAppendSupplementary, &icu::ReorderingBuffer::appendSupplementary>;
template struct Expose<RbInsert, &icu::ReorderingBuffer::insert>;
template struct Expose<RbSkipPrevious, &icu::ReorderingBuffer::skipPrevious>;
template struct Expose<RbPreviousCC, &icu::ReorderingBuffer::previousCC>;

template struct Expose<ImplDecomposeShort16, &icu::Normalizer2Impl::decomposeShort>;
template struct Expose<ImplDecomposeChar, &icu::Normalizer2Impl::decompose>;
template struct Expose<ImplRecompose, &icu::Normalizer2Impl::recompose>;
template struct Expose<ImplCopyLowPrefix, &icu::Normalizer2Impl::copyLowPrefixFromNulTerminated>;
template struct Expose<ImplGetCanonValue, &icu::Normalizer2Impl::getCanonValue>;

constexpr std::size_t GuestStringSize = 64;
constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;
constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t BufferIsReadonly = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int16_t AllStorageFlags = 0x1f;
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxStringCapacity = 0x7ffffff5;
constexpr std::int32_t GrowSize = 128;

struct GuestStringRaw {
    alignas(8) unsigned char bytes[GuestStringSize];
};

struct GuestReorderingLayout {
    const Icu::Normalizer2Impl* impl;
    Icu::UnicodeString* str;
    char16_t* start;
    char16_t* reorderStart;
    char16_t* limit;
    std::int32_t remainingCapacity;
    std::uint8_t lastCC;
    char16_t* codePointStart;
    char16_t* codePointLimit;
};

static_assert(sizeof(GuestStringRaw) == 64);
static_assert(sizeof(GuestReorderingLayout) == 64);
static_assert(sizeof(GuestReorderingLayout) == sizeof(icu::ReorderingBuffer));

[[noreturn]] void Invalid(const char* caller, const char* what) {
    throw std::invalid_argument(std::string(caller) + ": " + what);
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

template <typename T>
T ReadValue(const void* address, const char* caller, const char* what) {
    if (!address) Invalid(caller, what);
    T value{};
    if (!CopyIn(&value, address, sizeof(value))) Invalid(caller, what);
    return value;
}

template <typename T>
void WriteValue(void* address, const T& value, const char* caller, const char* what) {
    if (!address) Invalid(caller, what);
    if (!CopyOut(address, &value, sizeof(value))) Invalid(caller, what);
}

const icu::Normalizer2Impl& NativeImpl(const Icu::Normalizer2Impl* impl, const char* caller) {
    if (!impl) Invalid(caller, "null normalizer data");
    return *reinterpret_cast<const icu::Normalizer2Impl*>(impl);
}

template <typename T>
std::uintptr_t Address(const T* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

template <typename T>
std::size_t RangeCount(const T* first, const T* last, const char* caller) {
    if (Address(last) < Address(first)) Invalid(caller, "text range ends before it starts");
    const std::uintptr_t bytes = Address(last) - Address(first);
    if (bytes % sizeof(T) != 0) Invalid(caller, "misaligned text range");
    return bytes / sizeof(T);
}

template <typename T>
class GuestText {
public:
    GuestText(const T* first, std::size_t count, const char* caller)
        : origin(first), units(std::max<std::size_t>(count, 1)), size(count) {
        if (count != 0 && (!first || !CopyIn(units.data(), first, count * sizeof(T)))) Invalid(caller, "unreadable text");
    }

    GuestText(const T* first, std::vector<T> copied, std::size_t logicalSize)
        : origin(first), units(std::move(copied)), size(logicalSize) {}

    const T* Begin() const {
        return units.data();
    }

    const T* End() const {
        return units.data() + size;
    }

    const T* Guest(const T* host) const {
        return host ? origin + (host - units.data()) : nullptr;
    }

private:
    const T* origin;
    std::vector<T> units;
    std::size_t size;
};

template <typename T>
GuestText<T> ReadRange(const T* first, const T* last, const char* caller) {
    return GuestText<T>(first, RangeCount(first, last, caller), caller);
}

GuestText<char16_t> ReadTerminated16(const char16_t* first, const char* caller) {
    if (!first) Invalid(caller, "null text");
    std::vector<char16_t> units;
    for (;;) {
        char16_t unit = 0;
        if (!CopyIn(&unit, first + units.size(), sizeof(unit))) Invalid(caller, "unreadable text");
        units.push_back(unit);
        if (unit == u'\0') {
            const std::size_t length = units.size() - 1;
            return GuestText<char16_t>(first, std::move(units), length);
        }
    }
}

GuestText<char16_t> ReadSource16(const char16_t* first, const char16_t* last, const char* caller) {
    return last ? ReadRange(first, last, caller) : ReadTerminated16(first, caller);
}

template <typename T>
T Field(const GuestStringRaw& raw, std::size_t offset) {
    T value{};
    std::memcpy(&value, raw.bytes + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(GuestStringRaw& raw, std::size_t offset, T value) {
    std::memcpy(raw.bytes + offset, &value, sizeof(value));
}

std::int16_t StringFlags(const GuestStringRaw& raw) {
    return Field<std::int16_t>(raw, FlagsOffset);
}

void SetStringFlags(GuestStringRaw& raw, std::int16_t flags) {
    SetField(raw, FlagsOffset, flags);
}

char16_t* StringArray(const GuestStringRaw& raw) {
    return Field<char16_t*>(raw, ArrayOffset);
}

std::int32_t StringLength(const GuestStringRaw& raw) {
    const std::int16_t flags = StringFlags(raw);
    return flags >= 0 ? flags >> LengthShift : Field<std::int32_t>(raw, LongLengthOffset);
}

std::int32_t StringCapacity(const GuestStringRaw& raw) {
    return (StringFlags(raw) & UsingStackBuffer) ? StackCapacity : Field<std::int32_t>(raw, CapacityOffset);
}

void SetStringLength(GuestStringRaw& raw, std::int32_t length) {
    if (length <= MaxShortLength) {
        SetStringFlags(raw, static_cast<std::int16_t>((StringFlags(raw) & AllStorageFlags) | (length << LengthShift)));
    } else {
        SetStringFlags(raw, static_cast<std::int16_t>(StringFlags(raw) | LengthIsLarge));
        SetField(raw, LongLengthOffset, length);
    }
}

char16_t* GuestStackBuffer(Icu::UnicodeString* guestString) {
    return reinterpret_cast<char16_t*>(reinterpret_cast<unsigned char*>(guestString) + StackOffset);
}

std::int32_t* GuestRefCountPtr(const GuestStringRaw& raw) {
    return reinterpret_cast<std::int32_t*>(StringArray(raw)) - 1;
}

std::int32_t* ValidatedRefCountPtr(const GuestStringRaw& raw, const char* caller) {
    std::int32_t* countPtr = GuestRefCountPtr(raw);
    if (!countPtr || Address(countPtr) % alignof(std::int32_t) != 0 ||
        !GuestReadable_nid_no_patch(countPtr, sizeof(*countPtr)) ||
        !GuestWritable_nid_no_patch(countPtr, sizeof(*countPtr))) {
        Invalid(caller, "invalid string refcount");
    }
    return countPtr;
}

std::int32_t AtomicLoadRefCount(const GuestStringRaw& raw, const char* caller) {
    return __atomic_load_n(ValidatedRefCountPtr(raw, caller), __ATOMIC_ACQUIRE);
}

void ReleaseGuestArray(const GuestStringRaw& raw, const char* caller) {
    if (!(StringFlags(raw) & RefCounted)) return;
    std::int32_t* countPtr = ValidatedRefCountPtr(raw, caller);
    const std::int32_t previous = __atomic_fetch_sub(countPtr, 1, __ATOMIC_ACQ_REL);
    if (previous == 1) uprv_free_nid_postfix(countPtr);
}

std::vector<char16_t> ReadGuestStringUnits(const GuestStringRaw& raw, std::int32_t length, const char* caller) {
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (length == 0) return units;
    if (StringFlags(raw) & UsingStackBuffer) {
        if (length > StackCapacity) Invalid(caller, "corrupt short string length");
        std::memcpy(units.data(), raw.bytes + StackOffset, units.size() * sizeof(char16_t));
        return units;
    }
    const char16_t* array = StringArray(raw);
    if (!array || static_cast<std::size_t>(length) > (UINTPTR_MAX - Address(array)) / sizeof(char16_t)) {
        Invalid(caller, "invalid string buffer");
    }
    if (!CopyIn(units.data(), array, units.size() * sizeof(char16_t))) Invalid(caller, "unreadable string buffer");
    return units;
}

void WriteGuestStringUnits(GuestStringRaw& raw, const char16_t* units, std::int32_t count, const char* caller) {
    if (count == 0) return;
    if (StringFlags(raw) & UsingStackBuffer) {
        if (count > StackCapacity) Invalid(caller, "string exceeds stack capacity");
        std::memcpy(raw.bytes + StackOffset, units, static_cast<std::size_t>(count) * sizeof(char16_t));
        return;
    }
    char16_t* array = StringArray(raw);
    if (!array) Invalid(caller, "null string buffer");
    if (!CopyOut(array, units, static_cast<std::size_t>(count) * sizeof(char16_t))) Invalid(caller, "unwritable string buffer");
}

void SetGuestRawBogus(GuestStringRaw& raw, const char* caller) {
    ReleaseGuestArray(raw, caller);
    SetStringFlags(raw, IsBogus);
    SetField<char16_t*>(raw, ArrayOffset, nullptr);
    SetField<std::int32_t>(raw, CapacityOffset, 0);
}

void SetGuestStringBogus(Icu::UnicodeString* guestString, const char* caller) {
    auto raw = ReadValue<GuestStringRaw>(guestString, caller, "unreadable string");
    SetGuestRawBogus(raw, caller);
    WriteValue(guestString, raw, caller, "unwritable string");
}

bool AllocateGuestStringBuffer(GuestStringRaw& raw, std::int32_t capacity, const char* caller) {
    if (capacity <= StackCapacity) {
        SetStringFlags(raw, UsingStackBuffer);
        return true;
    }
    if (capacity <= MaxStringCapacity) {
        std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1) * sizeof(char16_t);
        bytes = (bytes + 15) & ~std::size_t{15};
        auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
        if (memory) {
            if (Address(memory) % alignof(std::int32_t) != 0 ||
                !GuestWritable_nid_no_patch(memory, sizeof(std::int32_t))) {
                Invalid(caller, "unwritable string allocation");
            }
            __atomic_store_n(memory, std::int32_t{1}, __ATOMIC_RELEASE);
            SetField(raw, ArrayOffset, reinterpret_cast<char16_t*>(memory + 1));
            SetField(raw, CapacityOffset,
                     static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t)));
            SetStringFlags(raw, RefCounted);
            return true;
        }
    }
    SetStringFlags(raw, IsBogus);
    SetField<char16_t*>(raw, ArrayOffset, nullptr);
    SetField<std::int32_t>(raw, CapacityOffset, 0);
    return false;
}

icu::UnicodeString ReadGuestString(const Icu::UnicodeString* guestString, const char* caller) {
    const auto raw = ReadValue<GuestStringRaw>(guestString, caller, "unreadable string");
    const std::int16_t flags = StringFlags(raw);
    icu::UnicodeString result;
    if (flags & IsBogus) {
        result.setToBogus();
        return result;
    }
    if (flags & OpenGetBuffer) {
        result.getBuffer(0);
        return result;
    }
    const std::int32_t length = StringLength(raw);
    if (length < 0) Invalid(caller, "negative string length");
    if (length == 0) return result;
    const std::vector<char16_t> units = ReadGuestStringUnits(raw, length, caller);
    result.setTo(units.data(), length);
    return result;
}

bool WriteGuestString(Icu::UnicodeString* guestString, const icu::UnicodeString& source, const char* caller) {
    auto raw = ReadValue<GuestStringRaw>(guestString, caller, "unreadable string");
    if (source.isBogus()) {
        SetGuestRawBogus(raw, caller);
        WriteValue(guestString, raw, caller, "unwritable string");
        return true;
    }
    const std::int32_t length = source.length();
    const std::int16_t flags = StringFlags(raw);
    const bool writable = !(flags & (OpenGetBuffer | IsBogus | BufferIsReadonly)) &&
                          (!(flags & RefCounted) || AtomicLoadRefCount(raw, caller) == 1);
    if (!writable || length > StringCapacity(raw)) {
        const GuestStringRaw saved = raw;
        if (AllocateGuestStringBuffer(raw, length, caller)) {
            ReleaseGuestArray(saved, caller);
        } else {
            raw = saved;
            SetGuestRawBogus(raw, caller);
            WriteValue(guestString, raw, caller, "unwritable string");
            return false;
        }
    }
    WriteGuestStringUnits(raw, source.getBuffer(), length, caller);
    SetStringLength(raw, length);
    WriteValue(guestString, raw, caller, "unwritable string");
    return true;
}

char16_t* OpenGuestStringBuffer(Icu::UnicodeString* guestString, std::int32_t minCapacity, bool preserveUnits,
                                std::int32_t& outCapacity, const char* caller,
                                std::int32_t preferredCapacity = -1) {
    auto raw = ReadValue<GuestStringRaw>(guestString, caller, "unreadable string");
    std::int32_t requested = minCapacity;
    if (requested == -1) requested = StringCapacity(raw);
    const std::int16_t flags = StringFlags(raw);
    if (requested < -1 || (flags & (OpenGetBuffer | IsBogus))) {
        outCapacity = StringCapacity(raw);
        return nullptr;
    }
    const std::int32_t existingLength = preserveUnits ? StringLength(raw) : 0;
    if (existingLength < 0) Invalid(caller, "negative string length");
    const std::int32_t targetCapacity = std::max(requested, existingLength);
    if (targetCapacity > MaxStringCapacity) {
        outCapacity = 0;
        return nullptr;
    }
    const bool writable = !(flags & BufferIsReadonly) &&
                          (!(flags & RefCounted) || AtomicLoadRefCount(raw, caller) == 1);
    const std::int32_t cappedPreferred =
        preferredCapacity > targetCapacity ? std::min(preferredCapacity, MaxStringCapacity) : targetCapacity;
    if (!writable || cappedPreferred > StringCapacity(raw)) {
        const std::vector<char16_t> existing =
            existingLength > 0 ? ReadGuestStringUnits(raw, existingLength, caller) : std::vector<char16_t>{};
        std::int32_t growCapacity = cappedPreferred;
        if (preferredCapacity <= targetCapacity && growCapacity > StackCapacity) {
            const std::int32_t delta = (growCapacity >> 2) + GrowSize;
            growCapacity = delta <= MaxStringCapacity - growCapacity ? growCapacity + delta : MaxStringCapacity;
        }
        const GuestStringRaw saved = raw;
        bool allocated = AllocateGuestStringBuffer(raw, growCapacity, caller);
        if (!allocated && targetCapacity < growCapacity) {
            if (writable && targetCapacity <= StringCapacity(saved)) {
                raw = saved;
            } else {
                allocated = AllocateGuestStringBuffer(raw, targetCapacity, caller);
            }
        }
        if (allocated) {
            WriteGuestStringUnits(raw, existing.data(), existingLength, caller);
            ReleaseGuestArray(saved, caller);
        } else if (StringFlags(raw) & IsBogus) {
            raw = saved;
            SetGuestRawBogus(raw, caller);
            WriteValue(guestString, raw, caller, "unwritable string");
            outCapacity = 0;
            return nullptr;
        }
    }
    SetStringFlags(raw, static_cast<std::int16_t>(StringFlags(raw) | OpenGetBuffer));
    SetStringLength(raw, 0);
    WriteValue(guestString, raw, caller, "unwritable string");
    outCapacity = StringCapacity(raw);
    return (StringFlags(raw) & UsingStackBuffer) ? GuestStackBuffer(guestString) : StringArray(raw);
}

void ReleaseGuestStringBuffer(Icu::UnicodeString* guestString, std::int32_t newLength, const char* caller) {
    auto raw = ReadValue<GuestStringRaw>(guestString, caller, "unreadable string");
    if (!(StringFlags(raw) & OpenGetBuffer) || newLength < -1) return;
    const std::int32_t capacity = StringCapacity(raw);
    if (newLength == -1) {
        const std::vector<char16_t> units = ReadGuestStringUnits(raw, capacity, caller);
        const auto zero = std::find(units.begin(), units.end(), u'\0');
        newLength = static_cast<std::int32_t>(zero - units.begin());
    } else if (newLength > capacity) {
        newLength = capacity;
    }
    SetStringLength(raw, newLength);
    SetStringFlags(raw, static_cast<std::int16_t>(StringFlags(raw) & ~OpenGetBuffer));
    WriteValue(guestString, raw, caller, "unwritable string");
}

const char16_t* MapHostToGuestPtr(const char16_t* hostPtr, const char16_t* hostStart, std::int32_t length,
                                  char16_t* guestStart) {
    if (!hostPtr || !hostStart || !guestStart || length < 0) return nullptr;
    const std::uintptr_t ptrAddr = Address(hostPtr);
    const std::uintptr_t startAddr = Address(hostStart);
    const std::uintptr_t maxBytes = static_cast<std::size_t>(length) * sizeof(char16_t);
    if (ptrAddr < startAddr || ptrAddr - startAddr > maxBytes) return nullptr;
    const std::uintptr_t byteOffset = ptrAddr - startAddr;
    if (byteOffset % sizeof(char16_t) != 0) return nullptr;
    return guestStart + byteOffset / sizeof(char16_t);
}

class GuestReorderingBridge {
public:
    GuestReorderingBridge(Icu::ReorderingBuffer* guestBuffer, const char* caller)
        : guest(guestBuffer), name(caller) {
        layout = ReadValue<GuestReorderingLayout>(guest, caller, "unreadable reordering buffer");
        if (!layout.impl || !layout.str) Invalid(caller, "corrupt reordering buffer");
        const auto& nativeImpl = NativeImpl(layout.impl, caller);
        if (layout.start) {
            const std::size_t len = RangeCount(layout.start, layout.limit, caller);
            if (Address(layout.reorderStart) < Address(layout.start) ||
                Address(layout.reorderStart) > Address(layout.limit) ||
                (Address(layout.reorderStart) - Address(layout.start)) % sizeof(char16_t) != 0) {
                Invalid(caller, "invalid reorder start");
            }
            if (layout.remainingCapacity < 0 ||
                len > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max() - layout.remainingCapacity)) {
                Invalid(caller, "invalid remaining capacity");
            }
            guestLength = static_cast<std::int32_t>(len);
            guestCapacity = guestLength + layout.remainingCapacity;
            char16_t* hostStart = hostStr.getBuffer(std::max<std::int32_t>(guestCapacity, 1));
            if (!hostStart) {
                ready = false;
                return;
            }
            if (guestLength > 0 && !CopyIn(hostStart, layout.start, static_cast<std::size_t>(guestLength) * sizeof(char16_t))) {
                Invalid(caller, "unreadable reordering contents");
            }
            initialHostStart = hostStart;
            hostBuf.emplace(nativeImpl, hostStr);
            (*hostBuf).*Get(RbStart{}) = hostStart;
            (*hostBuf).*Get(RbLimit{}) = hostStart + guestLength;
            (*hostBuf).*Get(RbReorderStart{}) =
                hostStart + (Address(layout.reorderStart) - Address(layout.start)) / sizeof(char16_t);
            (*hostBuf).*Get(RbRemainingCapacity{}) = layout.remainingCapacity;
            (*hostBuf).*Get(RbLastCC{}) = layout.lastCC;
            (*hostBuf).*Get(RbCodePointStart{}) = MapGuestToHostPtr(layout.codePointStart, hostStart);
            (*hostBuf).*Get(RbCodePointLimit{}) = MapGuestToHostPtr(layout.codePointLimit, hostStart);
        } else {
            if (layout.reorderStart || layout.limit) Invalid(caller, "corrupt empty reordering buffer");
            hostBuf.emplace(nativeImpl, hostStr);
        }
    }

    bool Ready() const {
        return ready;
    }

    icu::ReorderingBuffer& Native() {
        RequireReady();
        return *hostBuf;
    }

    const icu::ReorderingBuffer& Native() const {
        RequireReady();
        return *hostBuf;
    }

    [[nodiscard]] bool Sync(bool preserveRemainingCapacity = false) {
        char16_t* hostStart = (*hostBuf).*Get(RbStart{});
        if (!hostStart) {
            if (layout.start) {
                SetGuestStringBogus(layout.str, name);
            }
            layout.start = nullptr;
            layout.reorderStart = nullptr;
            layout.limit = nullptr;
            layout.remainingCapacity = 0;
            layout.codePointStart = nullptr;
            layout.codePointLimit = nullptr;
            WriteValue(guest, layout, name, "unwritable reordering buffer");
            return false;
        }
        const std::ptrdiff_t newLenDiff = (*hostBuf).*Get(RbLimit{}) - hostStart;
        const std::ptrdiff_t reorderDiff = (*hostBuf).*Get(RbReorderStart{}) - hostStart;
        const std::int32_t hostRem = (*hostBuf).*Get(RbRemainingCapacity{});
        const std::int32_t newLen = static_cast<std::int32_t>(newLenDiff);
        const bool hostResized = hostStart != initialHostStart || newLen > guestCapacity;
        if (!layout.start || hostResized) {
            const std::int32_t targetCap = preserveRemainingCapacity ? std::max(newLen, guestCapacity)
                                                                     : std::max(newLen, newLen + hostRem);
            if (layout.start) {
                ReleaseGuestStringBuffer(layout.str, 0, name);
            }
            std::int32_t allocatedCap = 0;
            char16_t* newGuestStart =
                OpenGuestStringBuffer(layout.str, std::max<std::int32_t>(targetCap, 8), false, allocatedCap, name);
            if (!newGuestStart) {
                layout.start = nullptr;
                layout.reorderStart = nullptr;
                layout.limit = nullptr;
                layout.remainingCapacity = 0;
                layout.codePointStart = nullptr;
                layout.codePointLimit = nullptr;
                WriteValue(guest, layout, name, "unwritable reordering buffer");
                return false;
            }
            layout.start = newGuestStart;
            guestCapacity = allocatedCap;
        }
        if (newLen > 0 && !CopyOut(layout.start, hostStart, static_cast<std::size_t>(newLen) * sizeof(char16_t))) {
            Invalid(name, "unwritable reordering contents");
        }
        layout.reorderStart = layout.start + reorderDiff;
        layout.limit = layout.start + newLen;
        if (!preserveRemainingCapacity) {
            layout.remainingCapacity = guestCapacity - newLen;
        }
        layout.lastCC = (*hostBuf).*Get(RbLastCC{});
        layout.codePointStart =
            const_cast<char16_t*>(MapHostToGuestPtr((*hostBuf).*Get(RbCodePointStart{}), hostStart, newLen, layout.start));
        layout.codePointLimit =
            const_cast<char16_t*>(MapHostToGuestPtr((*hostBuf).*Get(RbCodePointLimit{}), hostStart, newLen, layout.start));
        WriteValue(guest, layout, name, "unwritable reordering buffer");
        return true;
    }

private:
    char16_t* MapGuestToHostPtr(const char16_t* guestPtr, char16_t* hostStart) const {
        if (!guestPtr || !layout.start) return nullptr;
        if (Address(guestPtr) < Address(layout.start) || Address(guestPtr) > Address(layout.limit)) return nullptr;
        const std::uintptr_t byteOffset = Address(guestPtr) - Address(layout.start);
        if (byteOffset % sizeof(char16_t) != 0) return nullptr;
        return hostStart + byteOffset / sizeof(char16_t);
    }

    void RequireReady() const {
        if (!ready) throw std::runtime_error(std::string(name) + ": host allocation failed");
    }

    Icu::ReorderingBuffer* guest;
    const char* name;
    GuestReorderingLayout layout{};
    std::int32_t guestLength = 0;
    std::int32_t guestCapacity = 0;
    char16_t* initialHostStart = nullptr;
    bool ready = true;
    icu::UnicodeString hostStr;
    std::optional<icu::ReorderingBuffer> hostBuf;
};

void FailHostAllocation(Icu::Normalizer2Guest::Status& status) {
    if (U_SUCCESS(status.Native())) status.Native() = U_MEMORY_ALLOCATION_ERROR;
    status.Store();
}

std::int8_t SyncBridgeResult(GuestReorderingBridge& bridge, UBool ok, Icu::Normalizer2Guest::Status& status) {
    if (!bridge.Sync()) {
        if (U_SUCCESS(status.Native())) status.Native() = U_MEMORY_ALLOCATION_ERROR;
        ok = false;
    }
    status.Store();
    return static_cast<std::int8_t>(ok);
}

bool SyncBridgeStatus(GuestReorderingBridge& bridge, Icu::Normalizer2Guest::Status& status) {
    const bool ok = bridge.Sync();
    if (!ok && U_SUCCESS(status.Native())) status.Native() = U_MEMORY_ALLOCATION_ERROR;
    status.Store();
    return ok;
}

template <typename TOp>
bool ApplyWithOptions(const icu::Normalizer2* normalizer, std::int32_t options, UErrorCode& status, TOp&& op) {
    if (!(options & UNORM_UNICODE_3_2)) {
        op(*normalizer);
        return true;
    }
    const icu::UnicodeSet* filter = icu::uniset_getUnicode32Instance(status);
    if (U_FAILURE(status) || !filter) {
        if (U_SUCCESS(status)) status = U_MEMORY_ALLOCATION_ERROR;
        return false;
    }
    const icu::FilteredNormalizer2 filtered(*normalizer, *filter);
    op(filtered);
    return true;
}

void ConstructReorderingBuffer(Icu::ReorderingBuffer* buffer, const Icu::Normalizer2Impl* impl,
                               Icu::UnicodeString* dest, std::int32_t* status, const char* caller) {
    if (!buffer || !impl || !dest || !status) Invalid(caller, "null argument");
    (void)NativeImpl(impl, caller);
    Icu::Normalizer2Guest::Status guestStatus(status, caller);
    std::int32_t capacity = 0;
    char16_t* start = OpenGuestStringBuffer(dest, 8, false, capacity, caller);
    GuestReorderingLayout layout{};
    layout.impl = impl;
    layout.str = dest;
    layout.start = start;
    layout.reorderStart = start;
    layout.limit = start;
    layout.remainingCapacity = start ? capacity : 0;
    layout.lastCC = 0;
    if (!start && U_SUCCESS(guestStatus.Native())) {
        guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
    }
    WriteValue(buffer, layout, caller, "unwritable reordering buffer");
    guestStatus.Store();
}

void DestroyReorderingBuffer(Icu::ReorderingBuffer* buffer, const char* caller) {
    if (!buffer) return;
    const auto layout = ReadValue<GuestReorderingLayout>(buffer, caller, "unreadable reordering buffer");
    if (!layout.start) return;
    if (!layout.str) Invalid(caller, "null string in reordering buffer");
    const std::size_t length = RangeCount(layout.start, layout.limit, caller);
    if (length > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        Invalid(caller, "overflowing reordering buffer length");
    }
    ReleaseGuestStringBuffer(layout.str, static_cast<std::int32_t>(length), caller);
}

void RunNormalizerMode(const Icu::UnicodeString* source, std::int32_t mode, std::int32_t options,
                       Icu::UnicodeString* result, std::int32_t* status, const char* caller) {
    if (!source || !result) Invalid(caller, "null string");
    Icu::Normalizer2Guest::Status guestStatus(status, caller);
    const icu::UnicodeString hostSource = ReadGuestString(source, caller);
    if (hostSource.isBogus() || U_FAILURE(guestStatus.Native())) {
        SetGuestStringBogus(result, caller);
        if (U_SUCCESS(guestStatus.Native())) guestStatus.Native() = U_ILLEGAL_ARGUMENT_ERROR;
    } else {
        const icu::Normalizer2* normalizer =
            icu::Normalizer2Factory::getInstance(static_cast<UNormalizationMode>(mode), guestStatus.Native());
        if (U_SUCCESS(guestStatus.Native())) {
            icu::UnicodeString hostDest;
            const bool applied = ApplyWithOptions(normalizer, options, guestStatus.Native(),
                                                  [&](const icu::Normalizer2& norm) {
                                                      norm.normalize(hostSource, hostDest, guestStatus.Native());
                                                  });
            if (!applied) {
                SetGuestStringBogus(result, caller);
            } else if (U_SUCCESS(guestStatus.Native()) || hostDest.isBogus()) {
                if (!WriteGuestString(result, hostDest, caller) && U_SUCCESS(guestStatus.Native())) {
                    guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
                }
            }
        }
    }
    guestStatus.Store();
}

}

extern "C" {

void APS5_VABI _ZN6icu_6816ReorderingBufferC1ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const Icu::Normalizer2Impl* impl, Icu::UnicodeString* dest, std::int32_t* status) {
    ConstructReorderingBuffer(buffer, impl, dest, status, __func__);
}

void APS5_VABI _ZN6icu_6816ReorderingBufferC2ERKNS_15Normalizer2ImplERNS_13UnicodeStringER10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const Icu::Normalizer2Impl* impl, Icu::UnicodeString* dest, std::int32_t* status) {
    ConstructReorderingBuffer(buffer, impl, dest, status, __func__);
}

void APS5_VABI _ZN6icu_6816ReorderingBufferD1Ev(Icu::ReorderingBuffer* buffer) {
    DestroyReorderingBuffer(buffer, __func__);
}

void APS5_VABI _ZN6icu_6816ReorderingBufferD2Ev(Icu::ReorderingBuffer* buffer) {
    DestroyReorderingBuffer(buffer, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer4initEiR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t destCapacity, std::int32_t* status) {
    auto layout = ReadValue<GuestReorderingLayout>(buffer, __func__, "unreadable reordering buffer");
    if (!layout.impl || !layout.str) Invalid(__func__, "corrupt reordering buffer");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto raw = ReadValue<GuestStringRaw>(layout.str, __func__, "unreadable string");
    const std::int32_t length = (StringFlags(raw) & IsBogus) ? 0 : StringLength(raw);
    if (length < 0) Invalid(__func__, "negative string length");
    std::int32_t allocatedCap = 0;
    char16_t* guestStart = OpenGuestStringBuffer(layout.str, destCapacity, true, allocatedCap, __func__);
    if (!guestStart) {
        layout.start = nullptr;
        layout.reorderStart = nullptr;
        layout.limit = nullptr;
        layout.remainingCapacity = 0;
        WriteValue(buffer, layout, __func__, "unwritable reordering buffer");
        guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
        guestStatus.Store();
        return 0;
    }
    layout.start = guestStart;
    layout.limit = guestStart + length;
    layout.remainingCapacity = allocatedCap - length;
    layout.reorderStart = guestStart;
    if (length == 0) {
        layout.lastCC = 0;
        WriteValue(buffer, layout, __func__, "unwritable reordering buffer");
        guestStatus.Store();
        return 1;
    }
    WriteValue(buffer, layout, __func__, "unwritable reordering buffer");
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        SetGuestStringBogus(layout.str, __func__);
        layout.start = nullptr;
        layout.reorderStart = nullptr;
        layout.limit = nullptr;
        layout.remainingCapacity = 0;
        layout.codePointStart = nullptr;
        layout.codePointLimit = nullptr;
        WriteValue(buffer, layout, __func__, "unwritable reordering buffer");
        FailHostAllocation(guestStatus);
        return 0;
    }
    auto& hostBuf = bridge.Native();
    hostBuf.*Get(RbCodePointStart{}) = hostBuf.*Get(RbLimit{});
    const std::uint8_t last = (hostBuf.*Get(RbPreviousCC{}))();
    hostBuf.*Get(RbLastCC{}) = last;
    if (last > 1) {
        while ((hostBuf.*Get(RbPreviousCC{}))() > 1) {
        }
    }
    hostBuf.*Get(RbReorderStart{}) = hostBuf.*Get(RbCodePointLimit{});
    return static_cast<std::int8_t>(SyncBridgeStatus(bridge, guestStatus));
}

std::int8_t APS5_VABI _ZNK6icu_6816ReorderingBuffer6equalsEPKDsS2__nid_postfix(
    const Icu::ReorderingBuffer* buffer, const char16_t* start, const char16_t* limit) {
    const GuestReorderingBridge bridge(const_cast<Icu::ReorderingBuffer*>(buffer), __func__);
    const auto other = ReadRange(start, limit, __func__);
    return static_cast<std::int8_t>(bridge.Native().equals(other.Begin(), other.End()));
}

std::int8_t APS5_VABI _ZNK6icu_6816ReorderingBuffer6equalsEPKhS2__nid_postfix(
    const Icu::ReorderingBuffer* buffer, const std::uint8_t* otherStart, const std::uint8_t* otherLimit) {
    const GuestReorderingBridge bridge(const_cast<Icu::ReorderingBuffer*>(buffer), __func__);
    const auto other = ReadRange(otherStart, otherLimit, __func__);
    return static_cast<std::int8_t>(bridge.Native().equals(other.Begin(), other.End()));
}

std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer19appendSupplementaryEihR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t codePoint, std::uint8_t cc, std::int32_t* status) {
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return 0;
    }
    const UBool ok = (bridge.Native().*Get(RbAppendSupplementary{}))(codePoint, cc, guestStatus.Native());
    return SyncBridgeResult(bridge, ok, guestStatus);
}

std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer6appendEPKDsiahhR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const char16_t* s, std::int32_t length, std::int8_t isNfc,
    std::uint8_t leadCC, std::uint8_t trailCC, std::int32_t* status) {
    if (length < 0) Invalid(__func__, "negative length");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return 0;
    }
    const GuestText<char16_t> text(s, static_cast<std::size_t>(length), __func__);
    const UBool ok = bridge.Native().append(text.Begin(), length, isNfc != 0, leadCC, trailCC, guestStatus.Native());
    return SyncBridgeResult(bridge, ok, guestStatus);
}

std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer12appendZeroCCEiR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t codePoint, std::int32_t* status) {
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return 0;
    }
    const UBool ok = bridge.Native().appendZeroCC(codePoint, guestStatus.Native());
    return SyncBridgeResult(bridge, ok, guestStatus);
}

std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer12appendZeroCCEPKDsS2_R10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, const char16_t* start, const char16_t* limit, std::int32_t* status) {
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return 0;
    }
    const auto text = ReadRange(start, limit, __func__);
    const UBool ok = bridge.Native().appendZeroCC(text.Begin(), text.End(), guestStatus.Native());
    return SyncBridgeResult(bridge, ok, guestStatus);
}

void APS5_VABI _ZN6icu_6816ReorderingBuffer6removeEv_nid_postfix(Icu::ReorderingBuffer* buffer) {
    GuestReorderingBridge bridge(buffer, __func__);
    bridge.Native().remove();
    (void)bridge.Sync();
}

void APS5_VABI _ZN6icu_6816ReorderingBuffer12removeSuffixEi_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t suffixLength) {
    GuestReorderingBridge bridge(buffer, __func__);
    bridge.Native().removeSuffix(suffixLength);
    (void)bridge.Sync();
}

std::int8_t APS5_VABI _ZN6icu_6816ReorderingBuffer6resizeEiR10UErrorCode_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t appendLength, std::int32_t* status) {
    auto layout = ReadValue<GuestReorderingLayout>(buffer, __func__, "unreadable reordering buffer");
    if (!layout.str) Invalid(__func__, "null string in reordering buffer");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const std::size_t lengthSize = layout.start ? RangeCount(layout.start, layout.limit, __func__) : 0;
    const std::size_t reorderSize = layout.start ? RangeCount(layout.start, layout.reorderStart, __func__) : 0;
    if (lengthSize > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()) ||
        reorderSize > lengthSize) {
        Invalid(__func__, "corrupt reordering buffer offsets");
    }
    const std::int32_t length = static_cast<std::int32_t>(lengthSize);
    const std::int32_t reorderStartIndex = static_cast<std::int32_t>(reorderSize);
    const std::int64_t required = static_cast<std::int64_t>(length) + appendLength;
    if (required > MaxStringCapacity) {
        if (U_SUCCESS(guestStatus.Native())) guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
        guestStatus.Store();
        return 0;
    }
    std::vector<char16_t> existing(lengthSize);
    if (length > 0 && !CopyIn(existing.data(), layout.start, lengthSize * sizeof(char16_t))) {
        Invalid(__func__, "unreadable reordering contents");
    }
    const auto rawBefore = ReadValue<GuestStringRaw>(layout.str, __func__, "unreadable string");
    const std::int32_t oldCapacity = StringCapacity(rawBefore);
    if (layout.start) {
        ReleaseGuestStringBuffer(layout.str, length, __func__);
    }
    const std::int64_t doubled = static_cast<std::int64_t>(oldCapacity) * 2;
    const std::int64_t target64 = std::max<std::int64_t>({required, doubled, 256});
    const std::int32_t minCapacity = static_cast<std::int32_t>(std::max<std::int64_t>(required, 0));
    const std::int32_t preferredCapacity =
        target64 > MaxStringCapacity ? MaxStringCapacity : static_cast<std::int32_t>(target64);
    std::int32_t allocatedCap = 0;
    char16_t* newStart =
        OpenGuestStringBuffer(layout.str, minCapacity, false, allocatedCap, __func__, preferredCapacity);
    if (!newStart) {
        layout.start = nullptr;
        layout.reorderStart = nullptr;
        layout.limit = nullptr;
        layout.remainingCapacity = 0;
        WriteValue(buffer, layout, __func__, "unwritable reordering buffer");
        guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
        guestStatus.Store();
        return 0;
    }
    if (length > 0 && !CopyOut(newStart, existing.data(), lengthSize * sizeof(char16_t))) {
        Invalid(__func__, "unwritable reordering contents");
    }
    layout.start = newStart;
    layout.reorderStart = newStart + reorderStartIndex;
    layout.limit = newStart + length;
    layout.remainingCapacity = allocatedCap - length;
    WriteValue(buffer, layout, __func__, "unwritable reordering buffer");
    guestStatus.Store();
    return 1;
}

void APS5_VABI _ZN6icu_6816ReorderingBuffer12skipPreviousEv_nid_postfix(Icu::ReorderingBuffer* buffer) {
    GuestReorderingBridge bridge(buffer, __func__);
    auto& hostBuf = bridge.Native();
    if (!(hostBuf.*Get(RbStart{})) || hostBuf.*Get(RbCodePointStart{}) <= hostBuf.*Get(RbStart{})) {
        Invalid(__func__, "invalid iterator position");
    }
    (hostBuf.*Get(RbSkipPrevious{}))();
    (void)bridge.Sync();
}

std::uint8_t APS5_VABI _ZN6icu_6816ReorderingBuffer10previousCCEv_nid_postfix(Icu::ReorderingBuffer* buffer) {
    GuestReorderingBridge bridge(buffer, __func__);
    auto& hostBuf = bridge.Native();
    if (!(hostBuf.*Get(RbStart{})) || !(hostBuf.*Get(RbCodePointStart{}))) {
        Invalid(__func__, "invalid iterator position");
    }
    const std::uint8_t cc = (hostBuf.*Get(RbPreviousCC{}))();
    (void)bridge.Sync();
    return cc;
}

void APS5_VABI _ZN6icu_6816ReorderingBuffer6insertEih_nid_postfix(
    Icu::ReorderingBuffer* buffer, std::int32_t codePoint, std::uint8_t cc) {
    GuestReorderingBridge bridge(buffer, __func__);
    auto& hostBuf = bridge.Native();
    const std::int32_t unitCount = U16_LENGTH(codePoint);
    if (!(hostBuf.*Get(RbStart{})) || hostBuf.*Get(RbReorderStart{}) >= hostBuf.*Get(RbLimit{}) ||
        hostBuf.*Get(RbRemainingCapacity{}) < unitCount) {
        Invalid(__func__, "invalid insert state");
    }
    (hostBuf.*Get(RbInsert{}))(codePoint, cc);
    (void)bridge.Sync(true);
}

Icu::UnicodeString* APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const Icu::UnicodeString* src, Icu::UnicodeString* dest, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!src || !dest) Invalid(__func__, "null string");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const icu::UnicodeString hostSrc = ReadGuestString(src, __func__);
    icu::UnicodeString hostDest = ReadGuestString(dest, __func__);
    if (U_FAILURE(guestStatus.Native()) || src == dest || hostSrc.isBogus()) {
        if (U_SUCCESS(guestStatus.Native())) guestStatus.Native() = U_ILLEGAL_ARGUMENT_ERROR;
        SetGuestStringBogus(dest, __func__);
    } else {
        native.decompose(hostSrc, hostDest, guestStatus.Native());
        if (!WriteGuestString(dest, hostDest, __func__) && U_SUCCESS(guestStatus.Native())) {
            guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
        }
    }
    guestStatus.Store();
    return dest;
}

void APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_RNS_13UnicodeStringEiR10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit, Icu::UnicodeString* dest,
    std::int32_t destLengthEstimate, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!dest) Invalid(__func__, "null destination string");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadSource16(src, limit, __func__);
    icu::UnicodeString hostDest = ReadGuestString(dest, __func__);
    native.decompose(text.Begin(), limit ? text.End() : nullptr, hostDest, destLengthEstimate, guestStatus.Native());
    if (!WriteGuestString(dest, hostDest, __func__) && U_SUCCESS(guestStatus.Native())) {
        guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
    }
    guestStatus.Store();
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadSource16(src, limit, __func__);
    std::optional<GuestReorderingBridge> bridge;
    if (buffer) {
        bridge.emplace(buffer, __func__);
        if (!bridge->Ready()) {
            FailHostAllocation(guestStatus);
            return src;
        }
    }
    const char16_t* result = native.decompose(text.Begin(), limit ? text.End() : nullptr,
                                              bridge ? &bridge->Native() : nullptr, guestStatus.Native());
    if (bridge && !SyncBridgeStatus(*bridge, guestStatus)) return src;
    if (!bridge) guestStatus.Store();
    return text.Guest(result);
}

void APS5_VABI _ZNK6icu_6815Normalizer2Impl18decomposeAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit, std::int8_t doDecompose,
    Icu::UnicodeString* safeMiddle, Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!safeMiddle || !buffer) Invalid(__func__, "null argument");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadSource16(src, limit, __func__);
    icu::UnicodeString hostMiddle = ReadGuestString(safeMiddle, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return;
    }
    native.decomposeAndAppend(text.Begin(), text.End(), doDecompose != 0, hostMiddle, bridge.Native(),
                              guestStatus.Native());
    if (hostMiddle.isBogus() || !WriteGuestString(safeMiddle, hostMiddle, __func__)) {
        FailHostAllocation(guestStatus);
        return;
    }
    (void)SyncBridgeStatus(bridge, guestStatus);
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl14decomposeShortEPKDsS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    std::int8_t stopAtCompBoundary, std::int8_t onlyContiguous, Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!buffer) Invalid(__func__, "null reordering buffer");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadRange(src, limit, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return nullptr;
    }
    const char16_t* result = (native.*Get(ImplDecomposeShort16{}))(
        text.Begin(), text.End(), stopAtCompBoundary != 0, onlyContiguous != 0, bridge.Native(), guestStatus.Native());
    if (!SyncBridgeStatus(bridge, guestStatus)) return nullptr;
    return text.Guest(result);
}

const std::uint8_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl14decomposeShortEPKhS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const std::uint8_t* src, const std::uint8_t* limit,
    std::int8_t stopAtCompBoundary, std::int8_t onlyContiguous, Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!buffer) Invalid(__func__, "null reordering buffer");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadRange(src, limit, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return nullptr;
    }
    const std::uint8_t* result = Get(ImplDecomposeShort8{})(
        native, text.Begin(), text.End(), stopAtCompBoundary, onlyContiguous != 0, bridge.Native(),
        guestStatus.Native());
    if (!SyncBridgeStatus(bridge, guestStatus)) return nullptr;
    return text.Guest(result);
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl9decomposeEitRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, std::int32_t c, std::uint16_t norm16,
    Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!buffer) Invalid(__func__, "null reordering buffer");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return 0;
    }
    const UBool ok = (native.*Get(ImplDecomposeChar{}))(c, norm16, bridge.Native(), guestStatus.Native());
    return SyncBridgeResult(bridge, ok, guestStatus);
}

std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl7composeEPKDsS2_aaRNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    std::int8_t onlyContiguous, std::int8_t doCompose, Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!buffer) Invalid(__func__, "null reordering buffer");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadSource16(src, limit, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return 0;
    }
    const UBool ok = native.compose(text.Begin(), limit ? text.End() : nullptr, onlyContiguous != 0,
                                    doCompose != 0, bridge.Native(), guestStatus.Native());
    return SyncBridgeResult(bridge, ok, guestStatus);
}

void APS5_VABI _ZNK6icu_6815Normalizer2Impl16composeAndAppendEPKDsS2_aaRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    std::int8_t doCompose, std::int8_t onlyContiguous, Icu::UnicodeString* safeMiddle,
    Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!safeMiddle || !buffer) Invalid(__func__, "null argument");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadSource16(src, limit, __func__);
    icu::UnicodeString hostMiddle = ReadGuestString(safeMiddle, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return;
    }
    native.composeAndAppend(text.Begin(), text.End(), doCompose != 0, onlyContiguous != 0,
                            hostMiddle, bridge.Native(), guestStatus.Native());
    if (hostMiddle.isBogus() || !WriteGuestString(safeMiddle, hostMiddle, __func__)) {
        FailHostAllocation(guestStatus);
        return;
    }
    (void)SyncBridgeStatus(bridge, guestStatus);
}

void APS5_VABI _ZNK6icu_6815Normalizer2Impl9recomposeERNS_16ReorderingBufferEia_nid_postfix(
    const Icu::Normalizer2Impl* impl, Icu::ReorderingBuffer* buffer, std::int32_t recomposeStartIndex,
    std::int8_t onlyContiguous) {
    const auto& native = NativeImpl(impl, __func__);
    if (!buffer) Invalid(__func__, "null reordering buffer");
    GuestReorderingBridge bridge(buffer, __func__);
    if (recomposeStartIndex < 0 || recomposeStartIndex > bridge.Native().length()) {
        Invalid(__func__, "recompose start index out of range");
    }
    (native.*Get(ImplRecompose{}))(bridge.Native(), recomposeStartIndex, onlyContiguous != 0);
    (void)bridge.Sync();
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl7makeFCDEPKDsS2_PNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit,
    Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadSource16(src, limit, __func__);
    std::optional<GuestReorderingBridge> bridge;
    if (buffer) {
        bridge.emplace(buffer, __func__);
        if (!bridge->Ready()) {
            FailHostAllocation(guestStatus);
            return src;
        }
    }
    const char16_t* result = native.makeFCD(text.Begin(), text.End(),
                                            bridge ? &bridge->Native() : nullptr, guestStatus.Native());
    if (bridge && !SyncBridgeStatus(*bridge, guestStatus)) return src;
    if (!bridge) guestStatus.Store();
    return text.Guest(result);
}

void APS5_VABI _ZNK6icu_6815Normalizer2Impl16makeFCDAndAppendEPKDsS2_aRNS_13UnicodeStringERNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, const char16_t* limit, std::int8_t doMakeFCD,
    Icu::UnicodeString* safeMiddle, Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    if (!safeMiddle || !buffer) Invalid(__func__, "null argument");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadSource16(src, limit, __func__);
    icu::UnicodeString hostMiddle = ReadGuestString(safeMiddle, __func__);
    GuestReorderingBridge bridge(buffer, __func__);
    if (!bridge.Ready()) {
        FailHostAllocation(guestStatus);
        return;
    }
    native.makeFCDAndAppend(text.Begin(), text.End(), doMakeFCD != 0, hostMiddle, bridge.Native(),
                            guestStatus.Native());
    if (hostMiddle.isBogus() || !WriteGuestString(safeMiddle, hostMiddle, __func__)) {
        FailHostAllocation(guestStatus);
        return;
    }
    (void)SyncBridgeStatus(bridge, guestStatus);
}

const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl30copyLowPrefixFromNulTerminatedEPKDsiPNS_16ReorderingBufferER10UErrorCode_nid_postfix(
    const Icu::Normalizer2Impl* impl, const char16_t* src, std::int32_t minNoMaybeCP,
    Icu::ReorderingBuffer* buffer, std::int32_t* status) {
    const auto& native = NativeImpl(impl, __func__);
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const auto text = ReadTerminated16(src, __func__);
    std::optional<GuestReorderingBridge> bridge;
    if (buffer) {
        bridge.emplace(buffer, __func__);
        if (!bridge->Ready()) {
            FailHostAllocation(guestStatus);
            return src;
        }
    }
    const char16_t* result = (native.*Get(ImplCopyLowPrefix{}))(
        text.Begin(), minNoMaybeCP, bridge ? &bridge->Native() : nullptr, guestStatus.Native());
    if (bridge && !SyncBridgeStatus(*bridge, guestStatus)) return src;
    if (!bridge) guestStatus.Store();
    return text.Guest(result);
}

std::int32_t APS5_VABI _ZNK6icu_6815Normalizer2Impl13getCanonValueEi_nid_postfix(
    const Icu::Normalizer2Impl* impl, std::int32_t c) {
    const auto& native = NativeImpl(impl, __func__);
    UErrorCode status = U_ZERO_ERROR;
    if (!native.ensureCanonIterData(status)) {
        throw std::runtime_error(std::string(__func__) + ": canonical iterator data unavailable");
    }
    return (native.*Get(ImplGetCanonValue{}))(c);
}

void APS5_VABI _ZN6icu_6810Normalizer9normalizeERKNS_13UnicodeStringE18UNormalizationModeiRS1_R10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int32_t mode, std::int32_t options,
    Icu::UnicodeString* result, std::int32_t* status) {
    RunNormalizerMode(source, mode, options, result, status, __func__);
}

void APS5_VABI _ZN6icu_6810Normalizer7composeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int8_t compat, std::int32_t options,
    Icu::UnicodeString* result, std::int32_t* status) {
    RunNormalizerMode(source, compat ? UNORM_NFKC : UNORM_NFC, options, result, status, __func__);
}

void APS5_VABI _ZN6icu_6810Normalizer9decomposeERKNS_13UnicodeStringEaiRS1_R10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int8_t compat, std::int32_t options,
    Icu::UnicodeString* result, std::int32_t* status) {
    RunNormalizerMode(source, compat ? UNORM_NFKD : UNORM_NFD, options, result, status, __func__);
}

Icu::UnicodeString* APS5_VABI _ZN6icu_6810Normalizer11concatenateERKNS_13UnicodeStringES3_RS1_18UNormalizationModeiR10UErrorCode_nid_postfix(
    const Icu::UnicodeString* left, const Icu::UnicodeString* right, Icu::UnicodeString* result,
    std::int32_t mode, std::int32_t options, std::int32_t* status) {
    if (!left || !right || !result) Invalid(__func__, "null string");
    Icu::Normalizer2Guest::Status guestStatus(status, __func__);
    const icu::UnicodeString hostLeft = ReadGuestString(left, __func__);
    const icu::UnicodeString hostRight = ReadGuestString(right, __func__);
    if (hostLeft.isBogus() || hostRight.isBogus() || U_FAILURE(guestStatus.Native())) {
        SetGuestStringBogus(result, __func__);
        if (U_SUCCESS(guestStatus.Native())) guestStatus.Native() = U_ILLEGAL_ARGUMENT_ERROR;
    } else {
        icu::UnicodeString hostResult = hostLeft;
        const icu::Normalizer2* normalizer =
            icu::Normalizer2Factory::getInstance(static_cast<UNormalizationMode>(mode), guestStatus.Native());
        if (U_SUCCESS(guestStatus.Native())) {
            const bool applied = ApplyWithOptions(normalizer, options, guestStatus.Native(),
                                                  [&](const icu::Normalizer2& norm) {
                                                      norm.append(hostResult, hostRight, guestStatus.Native());
                                                  });
            if (!applied) {
                SetGuestStringBogus(result, __func__);
                guestStatus.Store();
                return result;
            }
        }
        if ((U_SUCCESS(guestStatus.Native()) || result != right || hostResult.isBogus()) &&
            !WriteGuestString(result, hostResult, __func__) && U_SUCCESS(guestStatus.Native())) {
            guestStatus.Native() = U_MEMORY_ALLOCATION_ERROR;
        }
    }
    guestStatus.Store();
    return result;
}

}
