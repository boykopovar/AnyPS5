// Derived from icu4c/source/common/filterednormalizer2.cpp and unistr.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/filterednormalizer2.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (filterednormalizer2.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/FilteredNormalizer2Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalization.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/bytestream.h"
#include "unicode/normalizer2.h"
#include "unicode/stringpiece.h"
#include "unicode/uniset.h"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Slot = const void*;
using GuestAppend = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

struct GuestUnicodeString {
    alignas(8) unsigned char raw[64]{};
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template <typename T>
T Load(const void* address, const char* caller) {
    T value{};
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest memory");
    }
    return value;
}

template <typename T>
void Store(void* address, const T& value, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyOut_nid_no_patch(address, &value, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
    }
}

template <typename T>
std::vector<T> LoadArray(const T* address, std::size_t count, const char* caller) {
    std::vector<T> result(count);
    if (count == 0) return result;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyIn_nid_no_patch(result.data(), address, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest array");
    }
    return result;
}

template <typename T>
void StoreArray(T* address, const T* values, std::size_t count, const char* caller) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyOut_nid_no_patch(address, values, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest array");
    }
}

template <typename T>
T Field(const GuestUnicodeString& str, std::size_t offset) {
    T value{};
    std::memcpy(&value, str.raw + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(GuestUnicodeString& str, std::size_t offset, T value) {
    std::memcpy(str.raw + offset, &value, sizeof(value));
}

void ReleaseGuestUnicodeString(GuestUnicodeString& str, const char* caller) {
    const auto flags = Field<std::int16_t>(str, FlagsOffset);
    if (!(flags & RefCounted)) return;
    auto* array = Field<char16_t*>(str, ArrayOffset);
    if (!array) return;
    auto* refCount = reinterpret_cast<std::int32_t*>(array) - 1;
    const auto refs = Load<std::int32_t>(refCount, caller) - 1;
    Store(refCount, refs, caller);
    if (refs == 0) uprv_free_nid_postfix(refCount);
}

void APS5_VABI GuestStringCompleteDestructor(void* self) {
    if (!self) return;
    auto str = Load<GuestUnicodeString>(self, __func__);
    ReleaseGuestUnicodeString(str, __func__);
    SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
    SetField<char16_t*>(str, ArrayOffset, nullptr);
    SetField<std::int32_t>(str, CapacityOffset, 0);
    Store(self, str, __func__);
}

void APS5_VABI GuestStringDeletingDestructor(void* self) {
    if (!self) return;
    GuestStringCompleteDestructor(self);
    uprv_free_nid_postfix(self);
}

const Slot* UnicodeStringVtable() {
    static const struct {
        std::ptrdiff_t offsetToTop;
        const void* typeInfo;
        Slot slots[3];
    } table{0, nullptr,
            {reinterpret_cast<Slot>(&GuestStringCompleteDestructor),
             reinterpret_cast<Slot>(&GuestStringDeletingDestructor),
             reinterpret_cast<Slot>(&_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix)}};
    return table.slots;
}

bool AssignGuestUnicodeString(void* address, const icu::UnicodeString& source, const char* caller) {
    auto str = Load<GuestUnicodeString>(address, caller);
    ReleaseGuestUnicodeString(str, caller);
    Slot existingVtable = Field<Slot>(str, 0);
    std::memset(str.raw, 0, sizeof(str.raw));
    SetField<Slot>(str, 0, existingVtable ? existingVtable : UnicodeStringVtable());
    if (source.isBogus()) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return true;
    }
    const std::int32_t length = source.length();
    if (length == 0) {
        SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
        Store(address, str, caller);
        return true;
    }
    const char16_t* units = source.getBuffer();
    if (length <= StackCapacity) {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(UsingStackBuffer | (length << LengthShift)));
        std::memcpy(str.raw + StackOffset, units, static_cast<std::size_t>(length) * sizeof(char16_t));
        Store(address, str, caller);
        return true;
    }
    if (length > MaxCapacity) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return false;
    }
    std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(length) + 1) * sizeof(char16_t);
    bytes = (bytes + 15) & ~std::size_t{15};
    auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
    if (!memory) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return false;
    }
    Store(memory, std::int32_t{1}, caller);
    auto* array = reinterpret_cast<char16_t*>(memory + 1);
    StoreArray(array, units, static_cast<std::size_t>(length), caller);
    const char16_t nul = u'\0';
    Store(array + length, nul, caller);
    const auto capacity = static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t));
    if (length <= MaxShortLength) {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | (length << LengthShift)));
    } else {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | LengthIsLarge));
        SetField<std::int32_t>(str, LongLengthOffset, length);
    }
    SetField<std::int32_t>(str, CapacityOffset, capacity);
    SetField<char16_t*>(str, ArrayOffset, array);
    Store(address, str, caller);
    return true;
}

icu::UnicodeString ReadGuestString(const void* address, bool& openGetBuffer, const char* caller) {
    const auto raw = Load<GuestUnicodeString>(address, caller);
    const auto flags = Field<std::int16_t>(raw, FlagsOffset);
    openGetBuffer = (flags & OpenGetBuffer) != 0;
    icu::UnicodeString result;
    if (openGetBuffer) return result;
    if (flags & IsBogus) {
        result.setToBogus();
        return result;
    }
    const std::int32_t length = flags >= 0 ? (flags >> LengthShift) : Field<std::int32_t>(raw, LongLengthOffset);
    if (length < 0) throw std::invalid_argument(std::string(caller) + ": negative UnicodeString length");
    if (length == 0) return result;
    if (flags & UsingStackBuffer) {
        if (length > StackCapacity) throw std::invalid_argument(std::string(caller) + ": invalid stack UnicodeString length");
        char16_t chars[StackCapacity];
        std::memcpy(chars, raw.raw + StackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(chars, length);
        return result;
    }
    const auto* array = Field<const char16_t*>(raw, ArrayOffset);
    if (!array) throw std::invalid_argument(std::string(caller) + ": null UnicodeString buffer");
    const std::vector<char16_t> units = LoadArray(array, static_cast<std::size_t>(length), caller);
    result.setTo(units.data(), length);
    return result;
}

const icu::FilteredNormalizer2& Filtered(const Icu::Normalizer2* normalizer, const char* caller) {
    if (!normalizer) throw std::invalid_argument(std::string(caller) + ": null FilteredNormalizer2");
    const auto* filtered = dynamic_cast<const icu::FilteredNormalizer2*>(reinterpret_cast<const icu::Normalizer2*>(normalizer));
    if (!filtered) throw std::invalid_argument(std::string(caller) + ": non-filtered Normalizer2");
    return *filtered;
}

USetSpanCondition ValidSpanCondition(std::int32_t spanCondition, const char* caller) {
    if (spanCondition != USET_SPAN_NOT_CONTAINED && spanCondition != USET_SPAN_SIMPLE) {
        throw std::invalid_argument(std::string(caller) + ": invalid span condition");
    }
    return static_cast<USetSpanCondition>(spanCondition);
}

std::string CopyUtf8Input(const char* data, std::int32_t length, const char* caller) {
    if (length < 0) throw std::invalid_argument(std::string(caller) + ": negative UTF-8 length");
    if (length == 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    const ErrnoGuard savedErrno;
    if (!ValidSpan(data, result.size()) || !GuestCopyIn_nid_no_patch(result.data(), data, result.size())) {
        throw std::invalid_argument(std::string(caller) + ": unreadable UTF-8 text");
    }
    return result;
}

void AppendSinkBytes(Icu::LocaleByteSink* sink, const std::string& bytes, const char* caller) {
    if (!sink) throw std::invalid_argument(std::string(caller) + ": null ByteSink");
    const std::uintptr_t vtable = Load<std::uintptr_t>(sink, caller);
    if (!vtable || vtable > std::numeric_limits<std::uintptr_t>::max() - 2 * sizeof(std::uintptr_t)) {
        throw std::invalid_argument(std::string(caller) + ": invalid ByteSink vtable");
    }
    const auto append = Load<GuestAppend>(reinterpret_cast<const void*>(vtable + 2 * sizeof(std::uintptr_t)), caller);
    if (!append) throw std::invalid_argument(std::string(caller) + ": null ByteSink::Append");
    if (!bytes.empty()) {
        append(sink, bytes.data(), static_cast<std::int32_t>(bytes.size()));
    }
}

void* AppendOrNormalizeSecond(const Icu::Normalizer2* normalizer, void* first, const void* second, bool doNormalize,
                              std::int32_t* error, const char* caller) {
    const auto& filtered = Filtered(normalizer, caller);
    return Icu::Normalizer2Guest::WithStatus<void*>(error, caller, [&](UErrorCode& status) -> void* {
        if (!first) throw std::invalid_argument(std::string(caller) + ": null first string");
        bool firstOpen = false;
        bool secondOpen = false;
        icu::UnicodeString firstHost = ReadGuestString(first, firstOpen, caller);
        const icu::UnicodeString secondHost = ReadGuestString(second, secondOpen, caller);
        if (firstOpen || secondOpen) {
            status = U_ILLEGAL_ARGUMENT_ERROR;
            return first;
        }
        if (U_FAILURE(status)) return first;
        if (first == second) {
            status = U_ILLEGAL_ARGUMENT_ERROR;
            return first;
        }
        if (doNormalize) {
            filtered.normalizeSecondAndAppend(firstHost, secondHost, status);
        } else {
            filtered.append(firstHost, secondHost, status);
        }
        if (firstHost.isBogus()) {
            status = U_MEMORY_ALLOCATION_ERROR;
        }
        if (!AssignGuestUnicodeString(first, firstHost, caller)) {
            status = U_MEMORY_ALLOCATION_ERROR;
        }
        return first;
    });
}

}

extern "C" {

void APS5_VABI _ZN6icu_6819FilteredNormalizer2D2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6819FilteredNormalizer2D1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6819FilteredNormalizer2D0Ev_nid_postfix(void* self) {
    if (!self) return;
    unorm2_close_nid_postfix(static_cast<Icu::Normalizer2*>(self));
}

std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216getDecompositionEiRNS_13UnicodeStringE_nid_postfix(
    const Icu::Normalizer2* normalizer, std::int32_t codePoint, void* decomposition) {
    const auto& filtered = Filtered(normalizer, __func__);
    if (!decomposition) throw std::invalid_argument(std::string(__func__) + ": null UnicodeString");
    bool open = false;
    icu::UnicodeString hostDecomp = ReadGuestString(decomposition, open, __func__);
    const UBool found = filtered.icu::FilteredNormalizer2::getDecomposition(codePoint, hostDecomp);
    if (found) AssignGuestUnicodeString(decomposition, hostDecomp, __func__);
    return static_cast<std::int8_t>(found != 0);
}

std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer219getRawDecompositionEiRNS_13UnicodeStringE_nid_postfix(
    const Icu::Normalizer2* normalizer, std::int32_t codePoint, void* decomposition) {
    const auto& filtered = Filtered(normalizer, __func__);
    if (!decomposition) throw std::invalid_argument(std::string(__func__) + ": null UnicodeString");
    bool open = false;
    icu::UnicodeString hostDecomp = ReadGuestString(decomposition, open, __func__);
    const UBool found = filtered.icu::FilteredNormalizer2::getRawDecomposition(codePoint, hostDecomp);
    if (found) AssignGuestUnicodeString(decomposition, hostDecomp, __func__);
    return static_cast<std::int8_t>(found != 0);
}

void* APS5_VABI _ZNK6icu_6819FilteredNormalizer29normalizeERKNS_13UnicodeStringERS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const void* source, void* destination, std::int32_t* error) {
    const char* caller = __func__;
    const auto& filtered = Filtered(normalizer, caller);
    return Icu::Normalizer2Guest::WithStatus<void*>(error, caller, [&](UErrorCode& status) -> void* {
        if (!destination) throw std::invalid_argument(std::string(caller) + ": null destination string");
        bool srcOpen = false;
        const icu::UnicodeString srcHost = ReadGuestString(source, srcOpen, caller);
        if (srcOpen) {
            status = U_ILLEGAL_ARGUMENT_ERROR;
            icu::UnicodeString bogus;
            bogus.setToBogus();
            AssignGuestUnicodeString(destination, bogus, caller);
            return destination;
        }
        if (U_FAILURE(status)) {
            icu::UnicodeString bogus;
            bogus.setToBogus();
            AssignGuestUnicodeString(destination, bogus, caller);
            return destination;
        }
        if (source == destination) {
            status = U_ILLEGAL_ARGUMENT_ERROR;
            return destination;
        }
        icu::UnicodeString destHost;
        filtered.icu::FilteredNormalizer2::normalize(srcHost, destHost, status);
        if (!AssignGuestUnicodeString(destination, destHost, caller)) {
            status = U_MEMORY_ALLOCATION_ERROR;
        }
        return destination;
    });
}

void* APS5_VABI _ZNK6icu_6819FilteredNormalizer29normalizeERKNS_13UnicodeStringERS1_17USetSpanConditionR10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const void* source, void* destination, std::int32_t spanCondition,
    std::int32_t* error) {
    const char* caller = __func__;
    const auto& filtered = Filtered(normalizer, caller);
    return Icu::Normalizer2Guest::WithStatus<void*>(error, caller, [&](UErrorCode& status) -> void* {
        if (!destination) throw std::invalid_argument(std::string(caller) + ": null destination string");
        if (U_FAILURE(status)) return destination;
        bool srcOpen = false;
        bool destOpen = false;
        const icu::UnicodeString srcHost = ReadGuestString(source, srcOpen, caller);
        icu::UnicodeString destHost = ReadGuestString(destination, destOpen, caller);
        const USetSpanCondition initialSpan = ValidSpanCondition(spanCondition, caller);
        if (initialSpan == USET_SPAN_SIMPLE && destHost.isEmpty()) {
            filtered.icu::FilteredNormalizer2::normalize(srcHost, destHost, status);
        } else {
            const icu::Normalizer2* base = nullptr;
            const icu::UnicodeSet* filter = nullptr;
            if (!Icu::Normalizer2Guest::TryFilteredParts(normalizer, base, filter)) {
                NotImplemented_nid_no_patch(caller);
            }
            USetSpanCondition currentSpan = initialSpan;
            icu::UnicodeString tempDest;
            for (std::int32_t prevSpanLimit = 0; prevSpanLimit < srcHost.length();) {
                const std::int32_t spanLimit = filter->span(srcHost, prevSpanLimit, currentSpan);
                const std::int32_t spanLength = spanLimit - prevSpanLimit;
                if (currentSpan == USET_SPAN_NOT_CONTAINED) {
                    if (spanLength != 0) destHost.append(srcHost, prevSpanLimit, spanLength);
                    currentSpan = USET_SPAN_SIMPLE;
                } else {
                    if (spanLength != 0) {
                        destHost.append(base->normalize(srcHost.tempSubStringBetween(prevSpanLimit, spanLimit), tempDest, status));
                        if (U_FAILURE(status)) break;
                    }
                    currentSpan = USET_SPAN_NOT_CONTAINED;
                }
                prevSpanLimit = spanLimit;
            }
        }
        if (!AssignGuestUnicodeString(destination, destHost, caller)) {
            status = U_MEMORY_ALLOCATION_ERROR;
        }
        return destination;
    });
}

void* APS5_VABI _ZNK6icu_6819FilteredNormalizer224normalizeSecondAndAppendERNS_13UnicodeStringERKS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, void* first, const void* second, std::int32_t* error) {
    return AppendOrNormalizeSecond(normalizer, first, second, true, error, __func__);
}

void* APS5_VABI _ZNK6icu_6819FilteredNormalizer224normalizeSecondAndAppendERNS_13UnicodeStringERKS1_aR10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, void* first, const void* second, std::int8_t doNormalize, std::int32_t* error) {
    return AppendOrNormalizeSecond(normalizer, first, second, doNormalize != 0, error, __func__);
}

void* APS5_VABI _ZNK6icu_6819FilteredNormalizer26appendERNS_13UnicodeStringERKS1_R10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, void* first, const void* second, std::int32_t* error) {
    return AppendOrNormalizeSecond(normalizer, first, second, false, error, __func__);
}

void APS5_VABI _ZNK6icu_6819FilteredNormalizer213normalizeUTF8EjNS_11StringPieceERNS_8ByteSinkEPNS_5EditsER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, std::uint32_t options, const char* data, std::int32_t length,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t* error) {
    const char* caller = __func__;
    const auto& filtered = Filtered(normalizer, caller);
    Icu::Normalizer2Guest::WithStatus<int>(error, caller, [&](UErrorCode& status) {
        if (U_FAILURE(status)) return 0;
        if (edits != nullptr) {
            status = U_UNSUPPORTED_ERROR;
            return 0;
        }
        const std::string utf8 = CopyUtf8Input(data, length, caller);
        std::string out;
        icu::StringByteSink<std::string> hostSink(&out);
        filtered.icu::FilteredNormalizer2::normalizeUTF8(options, icu::StringPiece(utf8), hostSink, nullptr, status);
        if (U_FAILURE(status)) return 0;
        AppendSinkBytes(sink, out, caller);
        return 0;
    });
}

void APS5_VABI _ZNK6icu_6819FilteredNormalizer213normalizeUTF8EjPKciRNS_8ByteSinkEPNS_5EditsE17USetSpanConditionR10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, std::uint32_t options, const char* data, std::int32_t length,
    Icu::LocaleByteSink* sink, void* edits, std::int32_t spanCondition, std::int32_t* error) {
    const char* caller = __func__;
    const auto& filtered = Filtered(normalizer, caller);
    Icu::Normalizer2Guest::WithStatus<int>(error, caller, [&](UErrorCode& status) {
        if (U_FAILURE(status)) return 0;
        if (edits != nullptr) {
            status = U_UNSUPPORTED_ERROR;
            return 0;
        }
        const std::string utf8 = CopyUtf8Input(data, length, caller);
        const USetSpanCondition initialSpan = ValidSpanCondition(spanCondition, caller);
        std::string out;
        icu::StringByteSink<std::string> hostSink(&out);
        if (initialSpan == USET_SPAN_SIMPLE) {
            filtered.icu::FilteredNormalizer2::normalizeUTF8(options, icu::StringPiece(utf8), hostSink, nullptr, status);
        } else {
            const icu::Normalizer2* base = nullptr;
            const icu::UnicodeSet* filter = nullptr;
            if (!Icu::Normalizer2Guest::TryFilteredParts(normalizer, base, filter)) {
                NotImplemented_nid_no_patch(caller);
            }
            USetSpanCondition currentSpan = initialSpan;
            const char* cursor = utf8.data();
            auto remaining = static_cast<std::int32_t>(utf8.size());
            while (remaining > 0) {
                const std::int32_t spanLength = filter->spanUTF8(cursor, remaining, currentSpan);
                if (currentSpan == USET_SPAN_NOT_CONTAINED) {
                    if (spanLength != 0 && (options & U_OMIT_UNCHANGED_TEXT) == 0) {
                        hostSink.Append(cursor, spanLength);
                    }
                    currentSpan = USET_SPAN_SIMPLE;
                } else {
                    if (spanLength != 0) {
                        base->normalizeUTF8(options, icu::StringPiece(cursor, spanLength), hostSink, nullptr, status);
                        if (U_FAILURE(status)) break;
                    }
                    currentSpan = USET_SPAN_NOT_CONTAINED;
                }
                cursor += spanLength;
                remaining -= spanLength;
            }
        }
        if (U_FAILURE(status)) return 0;
        AppendSinkBytes(sink, out, caller);
        return 0;
    });
}

}
