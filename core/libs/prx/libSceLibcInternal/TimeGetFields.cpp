/* Derived from Microsoft STL stl/inc/xloctime and stl/inc/xlocale (770da5aa457af11f0a796600e1aa6f7f6fce14a6) */
/* Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception */
#include "prx/libSceLibcInternal/include/TimeGetFields.hpp"
#include "prx/libSceLibcInternal/include/TimeGetOrder.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/GuestTime.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" {
extern std::uint64_t _ZNSt5ctypeIcE2idE_nid_postfix;
extern std::uint64_t _ZNSt5ctypeIwE2idE_nid_postfix;
extern std::int32_t _ZNSt6locale2id7_Id_cntE_nid_postfix;
}

namespace {

void RequireArgument(bool condition, const char* caller) {
    if (!condition) NotImplemented_nid_no_patch(caller);
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const char* caller, const char* what) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(caller) + ": unreadable " + what);
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* caller, const char* what) {
    const int savedErrno = errno;
    const bool writable = bytes == 0 || GuestWritable_nid_no_patch(destination, bytes);
    const bool copied = writable && GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(caller) + ": unwritable " + what);
}

template<typename TValue>
TValue Load(const void* source, const char* caller, const char* what) {
    TValue value{};
    CopyIn(&value, source, sizeof(value), caller, what);
    return value;
}

template<typename TValue>
void Store(void* destination, const TValue& value, const char* caller, const char* what) {
    CopyOut(destination, &value, sizeof(value), caller, what);
}

std::int32_t OrState(std::int32_t* state, std::int32_t bits, const char* caller) {
    const std::int32_t value = Load<std::int32_t>(state, caller, "state") | bits;
    Store(state, value, caller, "state");
    return value;
}

template<typename TChar>
class GuestFormat {
public:
    GuestFormat(const TChar* first, std::size_t count, const char* caller, const char* what) : first(first), count(count), caller(caller), what(what) {}

    GuestFormat(const GuestFormat&) = delete;
    GuestFormat& operator=(const GuestFormat&) = delete;

    TChar operator[](std::size_t index) {
        if (index - start >= size) Fill(index);
        return buffer[index - start];
    }

private:
    void Fill(std::size_t index) {
        const auto address = reinterpret_cast<std::uintptr_t>(first) + index * sizeof(TChar);
        const std::size_t toPageEnd = (4096 - address % 4096) / sizeof(TChar);
        const std::size_t length = std::min({count - index, buffer.size(), std::max<std::size_t>(toPageEnd, 1)});
        CopyIn(buffer.data(), first + index, length * sizeof(TChar), caller, what);
        start = index;
        size = length;
    }

    std::array<TChar, 256> buffer;
    const TChar* first;
    std::size_t count;
    const char* caller;
    const char* what;
    std::size_t start = 0;
    std::size_t size = 0;
};

const GuestLocale::TimeGetVtable* LoadTimeGetVtable(const GuestLocale::Facet* self, const char* caller) {
    return Load<const GuestLocale::TimeGetVtable*>(self, caller, "facet vtable");
}

template<typename TSlot>
TSlot LoadTimeGetSlot(const GuestLocale::TimeGetVtable* vtable, TSlot GuestLocale::TimeGetVtable::*slot, const char* caller) {
    const TSlot function = vtable != nullptr ? Load<TSlot>(&(vtable->*slot), caller, "facet vtable") : nullptr;
    RequireArgument(function != nullptr, caller);
    return function;
}

template<typename TChar>
std::vector<TChar> CopyFacetTable(const TChar* table, const char* caller) {
    RequireArgument(table != nullptr, caller);
    GuestFormat<TChar> source(table, SIZE_MAX, caller, "facet table");
    std::vector<TChar> copy;
    for (std::size_t index = 0;; ++index) {
        copy.push_back(source[index]);
        if (copy.back() == TChar{}) return copy;
    }
}

static_assert(sizeof(char16_t) == sizeof(std::uint16_t));
static_assert(sizeof(GuestLocale::InputIterator) == 0x10);
static_assert(offsetof(GuestLocale::Streambuf, reserved) + 6 * sizeof(void*) == 0x38);
static_assert(offsetof(GuestLocale::Streambuf, reservedCounts) + 2 * sizeof(void*) == 0x58);

constexpr std::size_t StreambufUnderflowSlot = 7;
constexpr std::size_t StreambufUflowSlot = 8;
static_assert(StreambufUnderflowSlot * sizeof(std::uintptr_t) == 0x38);
static_assert(StreambufUflowSlot * sizeof(std::uintptr_t) == 0x40);

constexpr std::int32_t IosEofBit = 0x1;
constexpr std::int32_t IosFailBit = 0x2;
constexpr short CtypeDigitMask = 0x20;
constexpr short CtypeSpaceMask = 0x44;

GuestLocale::Streambuf* IteratorBuffer(const GuestLocale::InputIterator& it) {
    return reinterpret_cast<GuestLocale::Streambuf*>(it.words[0]);
}

bool IteratorGot(const GuestLocale::InputIterator& it) {
    return (it.words[1] & 0xffu) != 0;
}

template<typename TChar>
TChar IteratorValue(const GuestLocale::InputIterator& it) {
    if constexpr (sizeof(TChar) == 1) {
        return static_cast<TChar>(static_cast<unsigned char>((it.words[1] >> 8) & 0xffu));
    } else {
        return static_cast<TChar>((it.words[1] >> 16) & 0xffffu);
    }
}

void SetIteratorEof(GuestLocale::InputIterator& it) {
    it.words[0] = 0;
    it.words[1] = 0;
}

template<typename TChar>
void SetIteratorCached(GuestLocale::InputIterator& it, TChar value) {
    if constexpr (sizeof(TChar) == 1) {
        it.words[1] = 1ull | (static_cast<std::uint64_t>(static_cast<unsigned char>(value)) << 8);
    } else {
        it.words[1] = 1ull | (static_cast<std::uint64_t>(static_cast<std::uint16_t>(value)) << 16);
    }
}

char** StreambufGetNext(GuestLocale::Streambuf* buffer) {
    return reinterpret_cast<char**>(const_cast<void*>(buffer->reserved[6]));
}

char** StreambufGetEnd(GuestLocale::Streambuf* buffer) {
    return reinterpret_cast<char**>(const_cast<void*>(buffer->reservedCounts[2]));
}

int CallStreambufVirtual(GuestLocale::Streambuf* buffer, std::size_t slot) {
    if (buffer->vtable == nullptr) return -1;
    const auto* slots = reinterpret_cast<const std::uintptr_t*>(buffer->vtable);
    using VirtualGet = int (APS5_VABI*)(GuestLocale::Streambuf*);
    const auto fn = reinterpret_cast<VirtualGet>(slots[slot]);
    return fn != nullptr ? fn(buffer) : -1;
}

template<typename TChar>
TChar Peek(GuestLocale::InputIterator& it) {
    if (IteratorGot(it)) return IteratorValue<TChar>(it);
    GuestLocale::Streambuf* buffer = IteratorBuffer(it);
    if (buffer == nullptr) {
        SetIteratorEof(it);
        return TChar{};
    }
    const auto* raw = reinterpret_cast<const std::uint8_t*>(buffer);
    char** getNext = nullptr;
    char** getEnd = nullptr;
    if (!GuestCopyIn_nid_no_patch(&getNext, raw + offsetof(GuestLocale::Streambuf, reserved) + 6 * sizeof(void*), sizeof(getNext)) ||
        !GuestCopyIn_nid_no_patch(&getEnd, raw + offsetof(GuestLocale::Streambuf, reservedCounts) + 2 * sizeof(void*), sizeof(getEnd)))
        throw std::invalid_argument("std::istreambuf_iterator: unreadable streambuf");
    char* next = nullptr;
    if (getNext != nullptr && !GuestCopyIn_nid_no_patch(&next, getNext, sizeof(next)))
        throw std::invalid_argument("std::istreambuf_iterator: unreadable get area");
    if (getNext != nullptr && next != nullptr && getEnd != nullptr) {
        char* end = nullptr;
        if (!GuestCopyIn_nid_no_patch(&end, getEnd, sizeof(end)))
            throw std::invalid_argument("std::istreambuf_iterator: unreadable get area");
        if (end != nullptr && (end - next) >= static_cast<std::ptrdiff_t>(sizeof(TChar))) {
            TChar value{};
            if (!GuestCopyIn_nid_no_patch(&value, next, sizeof(TChar)))
                throw std::invalid_argument("std::istreambuf_iterator: unreadable buffer");
            SetIteratorCached<TChar>(it, value);
            return value;
        }
    }
    int ch = -1;
    std::uintptr_t vtable = 0;
    if (!GuestCopyIn_nid_no_patch(&vtable, raw + offsetof(GuestLocale::Streambuf, vtable), sizeof(vtable)))
        throw std::invalid_argument("std::istreambuf_iterator: unreadable streambuf vtable");
    if (vtable != 0) {
        std::uintptr_t function = 0;
        if (!GuestCopyIn_nid_no_patch(&function, reinterpret_cast<const std::uint8_t*>(vtable) + StreambufUnderflowSlot * sizeof(std::uintptr_t),
                                      sizeof(function)))
            throw std::invalid_argument("std::istreambuf_iterator: unreadable streambuf vtable");
        if (function != 0) {
            using VirtualGet = int (APS5_VABI*)(GuestLocale::Streambuf*);
            ch = reinterpret_cast<VirtualGet>(function)(buffer);
        }
    }
    if (ch == -1) {
        SetIteratorEof(it);
        return TChar{};
    }
    const TChar value = static_cast<TChar>(ch);
    SetIteratorCached<TChar>(it, value);
    return value;
}

template<typename TChar>
void Inc(GuestLocale::InputIterator& it) {
    GuestLocale::Streambuf* buffer = IteratorBuffer(it);
    if (buffer == nullptr) return;
    char** getNext = StreambufGetNext(buffer);
    char** getEnd = StreambufGetEnd(buffer);
    if (getNext != nullptr && *getNext != nullptr && getEnd != nullptr && *getEnd != nullptr &&
        (*getEnd - *getNext) >= static_cast<std::ptrdiff_t>(sizeof(TChar))) {
        *getNext += sizeof(TChar);
        it.words[1] = 0;
        return;
    }
    if (CallStreambufVirtual(buffer, StreambufUflowSlot) == -1) {
        SetIteratorEof(it);
    } else {
        it.words[1] = 0;
    }
}

template<typename TChar>
bool Equal(GuestLocale::InputIterator& first, GuestLocale::InputIterator& last) {
    if (!IteratorGot(first)) Peek<TChar>(first);
    if (!IteratorGot(last)) Peek<TChar>(last);
    return (IteratorBuffer(first) == nullptr) == (IteratorBuffer(last) == nullptr);
}

void RequireWritableIterator(GuestLocale::InputIterator* iterator, const char* caller) {
    if (!GuestWritable_nid_no_patch(iterator, sizeof(GuestLocale::InputIterator)))
        throw std::invalid_argument(std::string(caller) + ": unwritable iterator");
}

template<typename TChar>
bool CompareIterators(GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, const char* caller) {
    GuestLocale::InputIterator left = Load<GuestLocale::InputIterator>(first, caller, "iterator");
    if (first == last) {
        if (!IteratorGot(left)) {
            RequireWritableIterator(first, caller);
            Peek<TChar>(left);
            Store(first, left, caller, "iterator");
        }
        return true;
    }
    GuestLocale::InputIterator right = Load<GuestLocale::InputIterator>(last, caller, "iterator");
    const bool peekLeft = !IteratorGot(left);
    if (peekLeft) RequireWritableIterator(first, caller);
    if (!IteratorGot(right)) RequireWritableIterator(last, caller);
    if (peekLeft) {
        Peek<TChar>(left);
        Store(first, left, caller, "iterator");
    }
    right = Load<GuestLocale::InputIterator>(last, caller, "iterator");
    if (!IteratorGot(right)) {
        RequireWritableIterator(last, caller);
        Peek<TChar>(right);
        Store(last, right, caller, "iterator");
    }
    return (IteratorBuffer(left) == nullptr) == (IteratorBuffer(right) == nullptr);
}

std::uint64_t EnsureFacetId(std::uint64_t& id) {
    std::atomic_ref<std::uint64_t> slot(id);
    if (slot.load() == 0) {
        _Locksyslock_nid_no_patch();
        if (slot.load() == 0) slot.store(static_cast<std::uint64_t>(++_ZNSt6locale2id7_Id_cntE_nid_postfix));
        _Unlocksyslock_nid_no_patch();
    }
    return slot.load();
}

const GuestLocale::Facet* FindFacet(const GuestLocale::IosBase* stream, std::uint64_t& id, GuestLocale::GlobalLocaleHold& hold) {
    const std::uint64_t index = EnsureFacetId(id);
    if (stream == nullptr || stream->locale == nullptr || *stream->locale == nullptr) return nullptr;
    const GuestLocale::Implementation* locale = *stream->locale;
    const GuestLocale::Facet* facet = index < locale->facetCount ? locale->facets[index] : nullptr;
    if (facet != nullptr || !locale->transparent) return facet;
    return hold.Find(index);
}

const GuestLocale::Facet* FindGlobalFacet(std::uint64_t& id, GuestLocale::GlobalLocaleHold& hold) {
    const std::uint64_t index = EnsureFacetId(id);
    return hold.Find(index);
}

template<typename TChar>
struct CtypeTraits;

template<>
struct CtypeTraits<char> {
    static const GuestLocale::Facet* FromStream(const GuestLocale::IosBase* stream, GuestLocale::GlobalLocaleHold& hold) {
        return FindFacet(stream, _ZNSt5ctypeIcE2idE_nid_postfix, hold);
    }

    static const GuestLocale::Facet* FromGlobal(GuestLocale::GlobalLocaleHold& hold) {
        return FindGlobalFacet(_ZNSt5ctypeIcE2idE_nid_postfix, hold);
    }

    static bool Is(const GuestLocale::Facet* ctype, short mask, char ch) {
        if (ctype != nullptr) {
            const auto* ct = reinterpret_cast<const GuestLocale::CtypeFacet*>(ctype);
            const short* table = ct->classification != nullptr ? ct->classification : _Getpctype_nid_no_patch();
            return (table[static_cast<unsigned char>(ch)] & mask) != 0;
        }
        return (_Getpctype_nid_no_patch()[static_cast<unsigned char>(ch)] & mask) != 0;
    }

    static char Narrow(const GuestLocale::Facet* ctype, char ch, char fallback) {
        if (ctype != nullptr && ctype->vtable != nullptr) {
            const auto* vt = reinterpret_cast<const GuestLocale::CtypeVtable*>(ctype->vtable);
            if (vt->narrow != nullptr) return vt->narrow(ctype, ch, fallback);
        }
        return ch;
    }

    static char ToLower(const GuestLocale::Facet* ctype, char ch) {
        if (ctype != nullptr) {
            if (ctype->vtable != nullptr) {
                const auto* vt = reinterpret_cast<const GuestLocale::CtypeVtable*>(ctype->vtable);
                if (vt->caseMethods[0] != nullptr) {
                    using DoToLower = char (APS5_VABI*)(const GuestLocale::Facet*, char);
                    return reinterpret_cast<DoToLower>(const_cast<void*>(vt->caseMethods[0]))(ctype, ch);
                }
            }
            const auto* ct = reinterpret_cast<const GuestLocale::CtypeFacet*>(ctype);
            if (ct->lower != nullptr) return static_cast<char>(ct->lower[static_cast<unsigned char>(ch)]);
        }
        return static_cast<char>(_Getptolower_nid_no_patch()[static_cast<unsigned char>(ch)]);
    }
};

template<>
struct CtypeTraits<std::uint16_t> {
    static const GuestLocale::Facet* FromStream(const GuestLocale::IosBase* stream, GuestLocale::GlobalLocaleHold& hold) {
        return FindFacet(stream, _ZNSt5ctypeIwE2idE_nid_postfix, hold);
    }

    static const GuestLocale::Facet* FromGlobal(GuestLocale::GlobalLocaleHold& hold) {
        return FindGlobalFacet(_ZNSt5ctypeIwE2idE_nid_postfix, hold);
    }

    static bool Is(const GuestLocale::Facet* ctype, short mask, std::uint16_t ch) {
        if (ctype != nullptr && ctype->vtable != nullptr) {
            const auto* vt = reinterpret_cast<const GuestLocale::WideCtypeVtable*>(ctype->vtable);
            if (vt->classificationMethods[0] != nullptr) {
                using DoIs = bool (APS5_VABI*)(const GuestLocale::Facet*, short, std::uint16_t);
                return reinterpret_cast<DoIs>(const_cast<void*>(vt->classificationMethods[0]))(ctype, mask, ch);
            }
        }
        const int narrowed = _Wctob_nid_postfix(ch);
        return narrowed != -1 && (_Getpctype_nid_no_patch()[static_cast<unsigned char>(narrowed)] & mask) != 0;
    }

    static char Narrow(const GuestLocale::Facet* ctype, std::uint16_t ch, char fallback) {
        if (ctype != nullptr && ctype->vtable != nullptr) {
            const auto* vt = reinterpret_cast<const GuestLocale::WideCtypeVtable*>(ctype->vtable);
            if (vt->narrow != nullptr) return vt->narrow(ctype, ch, fallback);
        }
        const int narrowed = _Wctob_nid_postfix(ch);
        return narrowed == -1 ? fallback : static_cast<char>(narrowed);
    }

    static std::uint16_t ToLower(const GuestLocale::Facet* ctype, std::uint16_t ch) {
        if (ctype != nullptr && ctype->vtable != nullptr) {
            const auto* vt = reinterpret_cast<const GuestLocale::WideCtypeVtable*>(ctype->vtable);
            if (vt->caseMethods[0] != nullptr) {
                using DoToLower = std::uint16_t (APS5_VABI*)(const GuestLocale::Facet*, std::uint16_t);
                return reinterpret_cast<DoToLower>(const_cast<void*>(vt->caseMethods[0]))(ctype, ch);
            }
        }
        return static_cast<std::uint16_t>(_Towlower_nid_postfix(ch, nullptr));
    }
};

template<typename TChar>
std::int32_t GetIntV2(GuestLocale::InputIterator& first, GuestLocale::InputIterator& last, int lo, int hi, int& val, int& digitsRead, const GuestLocale::Facet* ctype) {
    int hiDigits = 1;
    if (hi >= 10) {
        for (int limit = hi; limit >= 10; limit /= 10) ++hiDigits;
    }
    char ac[32];
    char* ptr = ac;
    digitsRead = 0;

    while (!Equal<TChar>(first, last) && digitsRead < hiDigits && CtypeTraits<TChar>::Is(ctype, CtypeSpaceMask, Peek<TChar>(first))) {
        Inc<TChar>(first);
        ++digitsRead;
    }

    if (!Equal<TChar>(first, last) && digitsRead < hiDigits) {
        const char sign = CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0');
        if (sign == '+' || sign == '-') {
            *ptr++ = sign;
            Inc<TChar>(first);
        }
    }

    while (!Equal<TChar>(first, last) && digitsRead < hiDigits &&
           CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0') == '0') {
        Inc<TChar>(first);
        ++digitsRead;
    }

    if (digitsRead > 0) *ptr++ = '0';

    char* const endLimit = &ac[sizeof(ac) - 1];
    while (!Equal<TChar>(first, last) && digitsRead < hiDigits) {
        const char ch = CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0');
        if (ch < '0' || ch > '9') break;
        if (ptr < endLimit) *ptr++ = ch;
        ++digitsRead;
        Inc<TChar>(first);
    }

    if (digitsRead == 0) ptr = ac;

    *ptr = '\0';
    char* endPtr = nullptr;
    int errnoVal = 0;
    const std::int64_t ans = _Stolx_nid_postfix(ac, &endPtr, 10, &errnoVal);
    std::int32_t state = 0;
    if (Equal<TChar>(first, last)) state |= IosEofBit;
    if (endPtr == ac || errnoVal != 0 || ans < lo || ans > hi) {
        state |= IosFailBit;
    } else {
        val = static_cast<int>(ans);
    }
    return state;
}

inline constexpr char kCharDays[] = ":Sun:Sunday:Mon:Monday:Tue:Tuesday:Wed:Wednesday:Thu:Thursday:Fri:Friday:Sat:Saturday";
inline constexpr char kCharMonths[] = ":Jan:January:Feb:February:Mar:March:Apr:April:May:May:Jun:June:Jul:July:Aug:August:Sep:September:Oct:October:Nov:November:Dec:December";
inline constexpr char kCharAmPm[] = ":AM:am:PM:pm";

template<typename TChar>
inline TChar FoldAscii(TChar ch) {
    if constexpr (sizeof(TChar) == 1) {
        const auto u = static_cast<unsigned char>(ch);
        if (u >= 'A' && u <= 'Z') {
            return static_cast<TChar>(u + ('a' - 'A'));
        }
        return ch;
    } else {
        if (ch >= u'A' && ch <= u'Z') {
            return static_cast<TChar>(ch + (u'a' - u'A'));
        }
        return ch;
    }
}

template<typename TChar>
bool IsAtEnd(GuestLocale::InputIterator& first, const GuestLocale::InputIterator* last) {
    if (IteratorBuffer(first) == nullptr) {
        return true;
    }
    if (last == nullptr || IteratorBuffer(*last) == nullptr) {
        if (!IteratorGot(first)) {
            Peek<TChar>(first);
        }
        return IteratorBuffer(first) == nullptr;
    }
    return Equal<TChar>(first, const_cast<GuestLocale::InputIterator&>(*last));
}

template<typename TChar>
int GuestCharValue(TChar ch) {
    if constexpr (sizeof(TChar) == 1) {
        return static_cast<signed char>(ch);
    } else {
        return static_cast<std::uint16_t>(ch);
    }
}

template<typename TTable, typename TInput, typename TSource>
int GetLocaleTextFrom(GuestLocale::InputIterator& first, const GuestLocale::InputIterator* last, std::size_t numFields, TSource& ptr) {
    if (IteratorBuffer(first) == nullptr) {
        return -2;
    }
    const TTable sep = ptr[0];
    const bool nulMarked = sep == TTable{};
    std::vector<std::size_t> fieldStarts;
    for (std::size_t off = 0; ptr[off] != TTable{}; ++off) {
        if (ptr[off] == sep) {
            if (numFields == SIZE_MAX) {
                throw std::length_error("string too long");
            }
            ++numFields;
            fieldStarts.push_back(off);
        }
    }
    if (numFields == 0) {
        return -2;
    }
    std::size_t nulOff = 0;
    while (ptr[nulOff] != TTable{}) {
        ++nulOff;
    }
    while (fieldStarts.size() < numFields) {
        fieldStarts.push_back(nulOff);
        if (nulMarked) {
            do {
                ++nulOff;
            } while (ptr[nulOff] != TTable{});
        }
    }

    std::string skip(numFields, '\0');
    int ans = -2;

    for (std::size_t col = 1; col < 128; ++col) {
        bool prefix = false;
        for (std::size_t field = 0; field < numFields; ++field) {
            if (skip[field] != '\0') {
                continue;
            }
            const std::size_t charOff = fieldStarts[field] + col;
            const TTable tableChar = (charOff >= nulOff) ? TTable{} : ptr[charOff];
            if (tableChar == sep || tableChar == TTable{}) {
                skip[field] = static_cast<char>(col);
                ans = static_cast<int>(field);
            } else if (IsAtEnd<TInput>(first, last) ||
                       GuestCharValue(FoldAscii(tableChar)) != GuestCharValue(FoldAscii(Peek<TInput>(first)))) {
                skip[field] = static_cast<char>(col);
            } else {
                prefix = true;
            }
        }
        if (!prefix || IsAtEnd<TInput>(first, last)) {
            break;
        }
        Inc<TInput>(first);
        ans = -1;
    }
    return ans;
}

template<typename TChar>
int GetLocaleText(GuestLocale::InputIterator& first, GuestLocale::InputIterator& last, std::size_t numFields, const TChar* ptr) {
    return GetLocaleTextFrom<TChar, TChar>(first, &last, numFields, ptr);
}

template<typename TTable, typename TInput>
int GetGuestLocaleText(GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, std::size_t numFields, const TTable* ptr, const char* caller) {
    if (first == nullptr || last == nullptr || ptr == nullptr) {
        return -2;
    }
    GuestLocale::InputIterator current = Load<GuestLocale::InputIterator>(first, caller, "iterator");
    GuestLocale::InputIterator end = Load<GuestLocale::InputIterator>(last, caller, "iterator");
    GuestFormat<TTable> table(ptr, SIZE_MAX, caller, "facet table");
    const int result = GetLocaleTextFrom<TTable, TInput>(current, &end, numFields, table);
    Store(first, current, caller, "iterator");
    Store(last, end, caller, "iterator");
    return result;
}

template<typename TChar>
std::int32_t GetTimeField(GuestLocale::InputIterator& first, GuestLocale::InputIterator& last, int lo, int hi, int* field, int& digitsRead, const GuestLocale::Facet* ctype, const char* caller) {
    int value = 0;
    const std::int32_t result = GetIntV2<TChar>(first, last, lo, hi, value, digitsRead, ctype);
    if ((result & IosFailBit) == 0) Store(field, value, caller, "time");
    return result;
}

template<typename TChar>
GuestLocale::InputIterator DoGetTimeImpl(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, const char* caller) {
    RequireArgument(self != nullptr && state != nullptr && time != nullptr, caller);
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = CtypeTraits<TChar>::FromStream(stream, hold);
    int dummyDigits = 0;
    std::int32_t current = GetTimeField<TChar>(first, last, 0, 23, &time->tm_hour, dummyDigits, ctype, caller);
    current |= Load<std::int32_t>(state, caller, "state");

    if (current != 0 || CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0') != ':') {
        current |= IosFailBit;
    } else {
        Inc<TChar>(first);
        current |= GetTimeField<TChar>(first, last, 0, 59, &time->tm_min, dummyDigits, ctype, caller);
    }

    if (current != 0 || CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0') != ':') {
        current |= IosFailBit;
    } else {
        Inc<TChar>(first);
        current |= GetTimeField<TChar>(first, last, 0, 60, &time->tm_sec, dummyDigits, ctype, caller);
    }

    Store(state, current, caller, "state");
    return first;
}

template<typename TChar>
GuestLocale::InputIterator DoGetYearImpl(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, const char* caller) {
    RequireArgument(self != nullptr && state != nullptr && time != nullptr, caller);
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = CtypeTraits<TChar>::FromStream(stream, hold);
    int ans = 0;
    int digitsRead = 0;
    const std::int32_t res = GetIntV2<TChar>(first, last, 0, 9999, ans, digitsRead, ctype);
    OrState(state, res, caller);
    if ((res & IosFailBit) == 0) {
        if (digitsRead <= 2) {
            Store(&time->tm_year, ans < 69 ? ans + 100 : ans, caller, "time");
        } else {
            Store(&time->tm_year, ans - 1900, caller, "time");
        }
    }
    return first;
}

template<typename TChar>
GuestLocale::InputIterator DoGetNameFieldImpl(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, std::int32_t* state, GuestTm* time, std::int32_t GuestTm::*field, const TChar* table, const char* caller) {
    RequireArgument(self != nullptr && state != nullptr && time != nullptr && table != nullptr, caller);
    const std::vector<TChar> names = CopyFacetTable(table, caller);
    const int num = GetLocaleText<TChar>(first, last, 0, names.data());
    if (num < 0) {
        OrState(state, IosFailBit, caller);
    } else {
        Store(&(time->*field), num >> 1, caller, "time");
    }
    return first;
}

inline constexpr std::int32_t DateOrderNoOrder = 0;
inline constexpr std::int32_t DateOrderDmy = 1;
inline constexpr std::int32_t DateOrderMdy = 2;
inline constexpr std::int32_t DateOrderYmd = 3;
inline constexpr std::int32_t DateOrderYdm = 4;

struct GuestTimeGetCharFacet {
    GuestLocale::Facet base;
    const char* days;
    const char* months;
    const char* amPm;
    std::int32_t dateOrder;
    std::array<mbstate_t*, 2> states;
};
static_assert(offsetof(GuestTimeGetCharFacet, days) == 0x10);
static_assert(offsetof(GuestTimeGetCharFacet, months) == 0x18);
static_assert(offsetof(GuestTimeGetCharFacet, amPm) == 0x20);
static_assert(offsetof(GuestTimeGetCharFacet, dateOrder) == 0x28);
static_assert(offsetof(GuestTimeGetCharFacet, states) == 0x30);
static_assert(sizeof(GuestTimeGetCharFacet) == 0x40);

struct GuestTimeGetWideFacet {
    GuestLocale::Facet base;
    const char16_t* days;
    const char16_t* months;
    const char16_t* amPm;
    std::int32_t dateOrder;
    std::uint32_t reserved;
};

static_assert(offsetof(GuestTimeGetWideFacet, days) == 0x10);
static_assert(offsetof(GuestTimeGetWideFacet, months) == 0x18);
static_assert(offsetof(GuestTimeGetWideFacet, amPm) == 0x20);
static_assert(offsetof(GuestTimeGetWideFacet, dateOrder) == 0x28);
static_assert(sizeof(GuestTimeGetWideFacet) == 0x30);

struct GuestTimePutCharFacet {
    GuestLocale::Facet base;
    GuestLocale::TimeInfo names;
};

static_assert(offsetof(GuestTimePutCharFacet, names) == 0x10);
static_assert(sizeof(GuestTimePutCharFacet) == 0xb8);

inline constexpr char16_t kWideDays[] = u":Sun:Sunday:Mon:Monday:Tue:Tuesday:Wed:Wednesday:Thu:Thursday:Fri:Friday:Sat:Saturday";
inline constexpr char16_t kWideMonths[] = u":Jan:January:Feb:February:Mar:March:Apr:April:May:May:Jun:June:Jul:July:Aug:August:Sep:September:Oct:October:Nov:November:Dec:December";
inline constexpr char16_t kWideAmPm[] = u":AM:am:PM:pm";

template<typename TChar>
std::int32_t GetIntImpl(const GuestLocale::Facet* self, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, int lo, int hi, int* val, const GuestLocale::Facet* ctype, const char* caller) {
    RequireArgument(self != nullptr && first != nullptr && last != nullptr && val != nullptr && ctype != nullptr, caller);
    GuestLocale::InputIterator begin = Load<GuestLocale::InputIterator>(first, caller, "iterator");
    GuestLocale::InputIterator end = first == last ? begin : Load<GuestLocale::InputIterator>(last, caller, "iterator");
    const GuestLocale::InputIterator beginBefore = begin;
    const GuestLocale::InputIterator endBefore = end;
    int value = 0;
    int digitsRead = 0;
    const std::int32_t result = GetIntV2<TChar>(begin, first == last ? begin : end, lo, hi, value, digitsRead, ctype);
    if (std::memcmp(&begin, &beginBefore, sizeof(begin)) != 0) Store(first, begin, caller, "iterator");
    if (first != last && std::memcmp(&end, &endBefore, sizeof(end)) != 0) Store(last, end, caller, "iterator");
    if ((result & IosFailBit) == 0) Store(val, value, caller, "value");
    return result;
}

template<typename TChar>
void SkipDateSeparator(GuestLocale::InputIterator& first, GuestLocale::InputIterator& last, const GuestLocale::Facet* ctype) {
    while (!Equal<TChar>(first, last) && CtypeTraits<TChar>::Is(ctype, CtypeSpaceMask, Peek<TChar>(first))) {
        Inc<TChar>(first);
    }
    if (!Equal<TChar>(first, last)) {
        const char ch = CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0');
        if (ch == ':' || ch == ',' || ch == '/') Inc<TChar>(first);
    }
    while (!Equal<TChar>(first, last) && CtypeTraits<TChar>::Is(ctype, CtypeSpaceMask, Peek<TChar>(first))) {
        Inc<TChar>(first);
    }
}

template<typename TChar>
void ParseDateMonth(GuestLocale::InputIterator& first, GuestLocale::InputIterator& last, std::int32_t* state, GuestTm* time, const GuestLocale::Facet* ctype, const char* caller) {
    int dummyDigits = 0;
    int month = Load<int>(&time->tm_mon, caller, "time");
    OrState(state, GetIntV2<TChar>(first, last, 1, 12, month, dummyDigits, ctype), caller);
    Store(&time->tm_mon, month - 1, caller, "time");
}

template<typename TChar>
GuestLocale::InputIterator DoGetDateImpl(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, const char* caller) {
    RequireArgument(self != nullptr && state != nullptr && time != nullptr, caller);
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = CtypeTraits<TChar>::FromStream(stream, hold);
    const auto* vtable = LoadTimeGetVtable(self, caller);
    const auto dateOrder = LoadTimeGetSlot(vtable, &GuestLocale::TimeGetVtable::dateOrder, caller);
    const auto getMonthname = LoadTimeGetSlot(vtable, &GuestLocale::TimeGetVtable::getMonthname, caller);
    const auto getYear = LoadTimeGetSlot(vtable, &GuestLocale::TimeGetVtable::getYear, caller);
    int dummyDigits = 0;
    std::int32_t dorder = dateOrder(self);
    if (dorder == DateOrderNoOrder) dorder = DateOrderMdy;

    if (!Equal<TChar>(first, last)) {
        if (!CtypeTraits<TChar>::Is(ctype, CtypeDigitMask, Peek<TChar>(first))) {
            first = getMonthname(self, first, last, stream, state, time);
            dorder = DateOrderMdy;
        } else if (dorder == DateOrderMdy) {
            ParseDateMonth<TChar>(first, last, state, time, ctype, caller);
        } else if (dorder == DateOrderDmy) {
            OrState(state, GetTimeField<TChar>(first, last, 1, 31, &time->tm_mday, dummyDigits, ctype, caller), caller);
        } else {
            first = getYear(self, first, last, stream, state, time);
        }
    }

    SkipDateSeparator<TChar>(first, last, ctype);

    if (!Equal<TChar>(first, last)) {
        if (!CtypeTraits<TChar>::Is(ctype, CtypeDigitMask, Peek<TChar>(first))) {
            if (dorder == DateOrderMdy) {
                OrState(state, IosFailBit, caller);
            } else {
                first = getMonthname(self, first, last, stream, state, time);
                if (dorder == DateOrderYdm) dorder = DateOrderYmd;
            }
        } else if (dorder == DateOrderDmy || dorder == DateOrderYmd) {
            ParseDateMonth<TChar>(first, last, state, time, ctype, caller);
        } else {
            OrState(state, GetTimeField<TChar>(first, last, 1, 31, &time->tm_mday, dummyDigits, ctype, caller), caller);
        }
    }

    SkipDateSeparator<TChar>(first, last, ctype);

    if (Equal<TChar>(first, last)) {
        OrState(state, IosFailBit, caller);
    } else if (!CtypeTraits<TChar>::Is(ctype, CtypeDigitMask, Peek<TChar>(first))) {
        if (dorder != DateOrderYdm) {
            OrState(state, IosFailBit, caller);
        } else {
            first = getMonthname(self, first, last, stream, state, time);
        }
    } else if (dorder == DateOrderYdm) {
        ParseDateMonth<TChar>(first, last, state, time, ctype, caller);
    } else if (dorder == DateOrderYmd) {
        OrState(state, GetTimeField<TChar>(first, last, 1, 31, &time->tm_mday, dummyDigits, ctype, caller), caller);
    } else {
        first = getYear(self, first, last, stream, state, time);
    }

    if (Equal<TChar>(first, last)) OrState(state, IosEofBit, caller);
    return first;
}

template<typename TChar>
GuestLocale::InputIterator DoGetFmtImpl(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, const char* fmtfirst, const char* caller) {
    RequireArgument(self != nullptr && state != nullptr && time != nullptr && fmtfirst != nullptr, caller);
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = CtypeTraits<TChar>::FromStream(stream, hold);
    const auto* vtable = LoadTimeGetVtable(self, caller);
    GuestFormat<char> format(fmtfirst, SIZE_MAX, caller, "format");

    for (std::size_t index = 0; format[index] != '\0'; ++index) {
        if (Equal<TChar>(first, last)) {
            OrState(state, IosFailBit, caller);
            break;
        }
        const char character = format[index];
        if (character == '%') {
            if (format[++index] == '\0') {
                OrState(state, IosFailBit, caller);
                break;
            }
            first = LoadTimeGetSlot(vtable, &GuestLocale::TimeGetVtable::get, caller)(self, first, last, stream, state, time, format[index], '\0');
        } else if (character == ' ') {
            while (!Equal<TChar>(first, last) && CtypeTraits<TChar>::Is(ctype, CtypeSpaceMask, Peek<TChar>(first))) {
                Inc<TChar>(first);
            }
        } else if (CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0') != character) {
            OrState(state, IosFailBit, caller);
            break;
        } else {
            Inc<TChar>(first);
        }
    }
    if (Equal<TChar>(first, last)) OrState(state, IosEofBit, caller);
    return first;
}

template<typename TChar>
GuestLocale::InputIterator DoGetImpl(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, char specifier, const TChar* amPmTable, const char* caller) {
    RequireArgument(self != nullptr && state != nullptr && time != nullptr && amPmTable != nullptr, caller);
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = CtypeTraits<TChar>::FromStream(stream, hold);
    const auto* vtable = LoadTimeGetVtable(self, caller);
    int ans = 0;
    int dummyDigits = 0;
    Store(state, std::int32_t{0}, caller, "state");

    switch (specifier) {
    case 'a':
    case 'A':
        first = LoadTimeGetSlot(vtable, &GuestLocale::TimeGetVtable::getWeekday, caller)(self, first, last, stream, state, time);
        break;
    case 'b':
    case 'B':
    case 'h':
        first = LoadTimeGetSlot(vtable, &GuestLocale::TimeGetVtable::getMonthname, caller)(self, first, last, stream, state, time);
        break;
    case 'c':
        first = DoGetFmtImpl<TChar>(self, first, last, stream, state, time, "%a %b %e %T %Y", caller);
        break;
    case 'C':
        if ((OrState(state, GetIntV2<TChar>(first, last, 0, 99, ans, dummyDigits, ctype), caller) & IosFailBit) == 0) Store(&time->tm_year, ans * 100 - 1900, caller, "time");
        break;
    case 'd':
    case 'e':
        OrState(state, GetTimeField<TChar>(first, last, 1, 31, &time->tm_mday, dummyDigits, ctype, caller), caller);
        break;
    case 'D':
    case 'x':
        first = DoGetFmtImpl<TChar>(self, first, last, stream, state, time, "%m / %d / %y", caller);
        break;
    case 'H':
        OrState(state, GetTimeField<TChar>(first, last, 0, 23, &time->tm_hour, dummyDigits, ctype, caller), caller);
        break;
    case 'I':
        if ((OrState(state, GetIntV2<TChar>(first, last, 1, 12, ans, dummyDigits, ctype), caller) & IosFailBit) == 0) Store(&time->tm_hour, ans == 12 ? 0 : ans, caller, "time");
        break;
    case 'j':
        OrState(state, GetTimeField<TChar>(first, last, 1, 366, &time->tm_yday, dummyDigits, ctype, caller), caller);
        break;
    case 'm':
        if ((OrState(state, GetIntV2<TChar>(first, last, 1, 12, ans, dummyDigits, ctype), caller) & IosFailBit) == 0) Store(&time->tm_mon, ans - 1, caller, "time");
        break;
    case 'M':
        OrState(state, GetTimeField<TChar>(first, last, 0, 59, &time->tm_min, dummyDigits, ctype, caller), caller);
        break;
    case 'n':
    case 't':
        first = DoGetFmtImpl<TChar>(self, first, last, stream, state, time, " ", caller);
        break;
    case 'p':
        ans = GetLocaleText<TChar>(first, last, 0, CopyFacetTable(amPmTable, caller).data());
        if (ans < 0) {
            OrState(state, IosFailBit, caller);
        } else if (ans > 1) {
            Store(&time->tm_hour, Load<int>(&time->tm_hour, caller, "time") + 12, caller, "time");
        }
        break;
    case 'r':
        first = DoGetFmtImpl<TChar>(self, first, last, stream, state, time, "%I : %M : %S %p", caller);
        break;
    case 'R':
        first = DoGetFmtImpl<TChar>(self, first, last, stream, state, time, "%H : %M", caller);
        break;
    case 'S':
        OrState(state, GetTimeField<TChar>(first, last, 0, 60, &time->tm_sec, dummyDigits, ctype, caller), caller);
        break;
    case 'T':
    case 'X':
        first = DoGetFmtImpl<TChar>(self, first, last, stream, state, time, "%H : %M : %S", caller);
        break;
    case 'U':
    case 'W':
        OrState(state, GetTimeField<TChar>(first, last, 0, 53, &time->tm_yday, dummyDigits, ctype, caller), caller);
        break;
    case 'w':
        OrState(state, GetTimeField<TChar>(first, last, 0, 6, &time->tm_wday, dummyDigits, ctype, caller), caller);
        break;
    case 'y':
        if ((OrState(state, GetIntV2<TChar>(first, last, 0, 99, ans, dummyDigits, ctype), caller) & IosFailBit) == 0) Store(&time->tm_year, ans < 69 ? ans + 100 : ans, caller, "time");
        break;
    case 'Y':
        if ((OrState(state, GetIntV2<TChar>(first, last, 0, 9999, ans, dummyDigits, ctype), caller) & IosFailBit) == 0) Store(&time->tm_year, ans - 1900, caller, "time");
        break;
    case '%':
        if (Equal<TChar>(first, last) || CtypeTraits<TChar>::Narrow(ctype, Peek<TChar>(first), '\0') != '%') {
            OrState(state, IosFailBit, caller);
        } else {
            Inc<TChar>(first);
        }
        break;
    default:
        OrState(state, IosFailBit, caller);
        break;
    }

    if (Equal<TChar>(first, last)) OrState(state, IosEofBit, caller);
    return first;
}

void APS5_VABI TimeFieldsDestroyFacet_nid_no_patch(GuestLocale::Facet*) {}

void APS5_VABI TimeFieldsDeleteFacet_nid_no_patch(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI TimeFieldsDestroyWideTimeGet_nid_no_patch(GuestLocale::Facet* self) {
    _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_postfix(self);
}

void APS5_VABI TimeFieldsDeleteWideTimeGet_nid_no_patch(GuestLocale::Facet* self) {
    _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_postfix(self);
    _ZdlPv_nid_no_patch(self);
}

void APS5_VABI TimeFieldsRetainFacet_nid_no_patch(GuestLocale::Facet* self) {
    RequireArgument(self != nullptr, __func__);
    std::atomic_ref<std::uint32_t>(self->references).fetch_add(1);
}

GuestLocale::Facet* APS5_VABI TimeFieldsReleaseFacet_nid_no_patch(GuestLocale::Facet* self) {
    RequireArgument(self != nullptr, __func__);
    return std::atomic_ref<std::uint32_t>(self->references).fetch_sub(1) == 1 ? self : nullptr;
}

std::int32_t APS5_VABI TimeFieldsWideDateOrder_nid_no_patch(const GuestLocale::Facet* self) {
    RequireArgument(self != nullptr, __func__);
    return Load<std::int32_t>(reinterpret_cast<const std::byte*>(self) + offsetof(GuestTimeGetWideFacet, dateOrder), __func__, "facet");
}

GuestLocale::OutputIterator APS5_VABI TimeFieldsCharDoPut_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, char fill, const GuestTm* time, char format, char modifier) {
    return LibcTimePutDoPut_nid_no_patch(self, out, stream, fill, time, format, modifier);
}

GuestLocale::OutputIterator APS5_VABI TimeFieldsWideDoPut_nid_no_patch(const GuestLocale::Facet* self, GuestLocale::OutputIterator out, GuestLocale::IosBase* stream, std::uint16_t fill, const GuestTm* time, char format, char modifier) {
    return LibcWideTimePutDoPut_nid_no_patch(self, out, stream, fill, time, format, modifier);
}

void APS5_VABI TimeFieldsDeleteCharTimeGet_nid_no_patch(GuestLocale::Facet* self) {
    _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_no_patch(self);
}

std::int32_t APS5_VABI TimeFieldsCharDateOrder_nid_no_patch(const GuestLocale::Facet* self) {
    return _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE13do_date_orderEv_nid_postfix(self);
}

const GuestLocale::TimeGetVtable g_charTimeGetVtable{
    {_ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix, TimeFieldsDeleteCharTimeGet_nid_no_patch, TimeFieldsRetainFacet_nid_no_patch, TimeFieldsReleaseFacet_nid_no_patch},
    TimeFieldsCharDateOrder_nid_no_patch,
    _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE11do_get_timeES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE11do_get_dateES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE14do_get_weekdayES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE16do_get_monthnameES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE11do_get_yearES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmcc_nid_postfix,
};

const GuestLocale::TimeGetVtable g_wideTimeGetVtable{
    {TimeFieldsDestroyWideTimeGet_nid_no_patch, TimeFieldsDeleteWideTimeGet_nid_no_patch, TimeFieldsRetainFacet_nid_no_patch, TimeFieldsReleaseFacet_nid_no_patch},
    TimeFieldsWideDateOrder_nid_no_patch,
    _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE11do_get_timeES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE11do_get_dateES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE14do_get_weekdayES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE16do_get_monthnameES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE11do_get_yearES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix,
    _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmcc_nid_postfix,
};

const std::uint16_t* WideFieldTable(const GuestLocale::Facet* self, const char16_t* GuestTimeGetWideFacet::*field, const char16_t* fallback) {
    if (self != nullptr && LoadTimeGetVtable(self, __func__) == &g_wideTimeGetVtable) {
        return reinterpret_cast<const std::uint16_t*>(Load<const char16_t*>(&(reinterpret_cast<const GuestTimeGetWideFacet*>(self)->*field), __func__, "facet"));
    }
    return reinterpret_cast<const std::uint16_t*>(fallback);
}

const GuestLocale::TimePutVtable g_timePutCharVtable{
    {TimeFieldsDestroyFacet_nid_no_patch, TimeFieldsDeleteFacet_nid_no_patch, TimeFieldsRetainFacet_nid_no_patch, TimeFieldsReleaseFacet_nid_no_patch},
    TimeFieldsCharDoPut_nid_no_patch,
};

const GuestLocale::WideTimePutVtable g_timePutWideVtable{
    {TimeFieldsDestroyFacet_nid_no_patch, TimeFieldsDeleteFacet_nid_no_patch, TimeFieldsRetainFacet_nid_no_patch, TimeFieldsReleaseFacet_nid_no_patch},
    TimeFieldsWideDoPut_nid_no_patch,
};

struct ScopedClassicLocinfo {
    GuestLocale::LocinfoStorage storage{};
    bool active = false;

    explicit ScopedClassicLocinfo(const char* localeName) {
        _ZNSt8_LocinfoC1EPKc_nid_postfix(&storage, localeName);
        active = true;
    }

    ~ScopedClassicLocinfo() {
        if (active) _ZNSt8_LocinfoD1Ev_nid_postfix(&storage);
    }
};

GuestLocale::Facet MakeFacetHeader(const GuestLocale::FacetVtable* vtable, std::size_t refs) {
    return {vtable, static_cast<std::uint32_t>(refs), static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32)};
}

void InitCharTimeGetFacet(GuestLocale::Facet* self, std::size_t refs, const char* caller) {
    const GuestTimeGetCharFacet facet{{&g_charTimeGetVtable.facet, static_cast<std::uint32_t>(refs), 0}, kCharDays, kCharMonths, kCharAmPm,
                                      DateOrderMdy, {_Getpmbstate_nid_no_patch(), _Getpwcstate_nid_no_patch()}};
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(self, sizeof(facet));
    errno = savedErrno;
    if (!writable) throw std::invalid_argument(std::string(caller) + ": unwritable facet");
    CopyOut(self, &facet.base, offsetof(GuestLocale::Facet, reserved), caller, "facet header");
    constexpr auto namesOffset = offsetof(GuestTimeGetCharFacet, days);
    constexpr auto namesSize = offsetof(GuestTimeGetCharFacet, dateOrder) + sizeof(facet.dateOrder) - namesOffset;
    CopyOut(reinterpret_cast<std::byte*>(self) + namesOffset, reinterpret_cast<const std::byte*>(&facet) + namesOffset, namesSize, caller, "facet names");
    Store(reinterpret_cast<std::byte*>(self) + offsetof(GuestTimeGetCharFacet, states), facet.states, caller, "facet");
}

void ConstructCharTimeGetFacet(GuestLocale::Facet* self, const char* localeName, std::size_t refs, const char* caller) {
    if (self == nullptr) GuestFault_nid_no_patch(caller);
    ScopedClassicLocinfo locinfo(localeName);
    InitCharTimeGetFacet(self, refs, caller);
}

void ConstructCharTimeGetFromLocinfo(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs, const char* caller) {
    if (self == nullptr || info == nullptr) GuestFault_nid_no_patch(caller);
    const auto locale = Load<GuestLocale::LocinfoStorage>(info, caller, "_Locinfo");
    if (std::ranges::any_of(locale.bytes, [](unsigned char byte) { return byte != 0; }))
        NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
    InitCharTimeGetFacet(self, refs, caller);
}

void InitWideTimeGetFacet(GuestLocale::Facet* self, std::size_t refs, const char* caller) {
    const GuestTimeGetWideFacet facet{MakeFacetHeader(&g_wideTimeGetVtable.facet, refs), kWideDays, kWideMonths, kWideAmPm, DateOrderMdy, 0};
    Store(self, facet, caller, "facet");
}

void ConstructWideTimeGetFacet(GuestLocale::Facet* self, const char* localeName, std::size_t refs, const char* caller) {
    if (self == nullptr) GuestFault_nid_no_patch(caller);
    ScopedClassicLocinfo locinfo(localeName);
    InitWideTimeGetFacet(self, refs, caller);
}

void ConstructWideTimeGetFromLocinfo(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs, const char* caller) {
    if (self == nullptr || info == nullptr) GuestFault_nid_no_patch(caller);
    InitWideTimeGetFacet(self, refs, caller);
}

void InitTimePutCharFacet(GuestLocale::Facet* self, std::size_t refs) {
    const GuestTimePutCharFacet facet{MakeFacetHeader(&g_timePutCharVtable.facet, refs), *_Getptimes_nid_postfix()};
    Store(self, facet, __func__, "facet");
}

} // namespace

extern "C" {

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1EPKcm_nid_postfix(GuestLocale::Facet* self, const char* localeName, std::size_t refs) {
    ConstructCharTimeGetFacet(self, localeName, refs, __func__);
}

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2EPKcm_nid_no_patch(GuestLocale::Facet* self, const char* localeName, std::size_t refs) {
    ConstructCharTimeGetFacet(self, localeName, refs, __func__);
}
APS5_EXPORT("M0n7l76UVyE", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2EPKcm_nid_no_patch);

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    ConstructCharTimeGetFacet(self, "C", refs, __func__);
}

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch(GuestLocale::Facet* self, std::size_t refs) {
    ConstructCharTimeGetFacet(self, "C", refs, __func__);
}
APS5_EXPORT("dU8Q2yzFNQg", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_no_patch);

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    ConstructCharTimeGetFromLocinfo(self, info, refs, __func__);
}
APS5_EXPORT("iO5AOflrTaA", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_no_patch);

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    ConstructCharTimeGetFromLocinfo(self, info, refs, __func__);
}
APS5_EXPORT("l7OtvplI42U", _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEC2ERKSt8_Locinfom_nid_no_patch);

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1EPKcm_nid_postfix(GuestLocale::Facet* self, const char* localeName, std::size_t refs) {
    ConstructWideTimeGetFacet(self, localeName, refs, __func__);
}

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2EPKcm_nid_postfix(GuestLocale::Facet* self, const char* localeName, std::size_t refs) {
    ConstructWideTimeGetFacet(self, localeName, refs, __func__);
}

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    ConstructWideTimeGetFacet(self, "C", refs, __func__);
}

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    ConstructWideTimeGetFacet(self, "C", refs, __func__);
}

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    ConstructWideTimeGetFromLocinfo(self, info, refs, __func__);
}

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    ConstructWideTimeGetFromLocinfo(self, info, refs, __func__);
}

std::size_t APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetcatEPPKNSt6locale5facetEPKS5__nid_postfix(GuestLocale::Facet** facet, const GuestLocale::Implementation* const* locale) {
    if (facet != nullptr) {
        GuestLocale::Facet* existing = Load<GuestLocale::Facet*>(facet, __func__, "facet pointer");
        if (existing == nullptr) {
            if (locale == nullptr) GuestFault_nid_no_patch(__func__);
            const GuestLocale::Implementation* implementation = Load<const GuestLocale::Implementation*>(locale, __func__, "locale pointer");
            const char* name = "";
            if (implementation != nullptr) {
                name = Load<const char*>(&implementation->name, __func__, "locale name");
                if (name == nullptr) name = "";
            }
            const int savedErrno = errno;
            struct ErrnoRestore {
                int value;
                ~ErrnoRestore() { errno = value; }
            } restore{savedErrno};
            struct FacetGuard {
                void* ptr;
                ~FacetGuard() {
                    if (ptr != nullptr) _ZdlPv_nid_no_patch(ptr);
                }
            } guard{_Znwm_nid_no_patch(sizeof(GuestTimeGetWideFacet))};
            ConstructWideTimeGetFacet(static_cast<GuestLocale::Facet*>(guard.ptr), name, 0, __func__);
            auto* object = static_cast<GuestLocale::Facet*>(guard.ptr);
            Store(facet, object, __func__, "facet pointer");
            guard.ptr = nullptr;
        }
    }
    return 5;
}

void APS5_VABI _ZNSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEED2Ev_nid_postfix(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED0Ev_nid_postfix(GuestLocale::Facet* self) {
    TimeFieldsDeleteWideTimeGet_nid_no_patch(self);
}

void APS5_VABI _ZNSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEED2Ev_nid_postfix(GuestLocale::Facet* self) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    ScopedClassicLocinfo locinfo("C");
    InitTimePutCharFacet(self, refs);
}

void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage*, std::size_t refs) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    InitTimePutCharFacet(self, refs);
}

void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    ScopedClassicLocinfo locinfo("C");
    InitTimePutCharFacet(self, refs);
}

void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEE5_InitERKSt8_Locinfo_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage*) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    Store(reinterpret_cast<std::byte*>(self) + offsetof(GuestTimePutCharFacet, names), *_Getptimes_nid_postfix(), __func__, "facet");
}

void APS5_VABI _ZNSt8time_putIcSt19ostreambuf_iteratorIcSt11char_traitsIcEEED0Ev_nid_postfix(GuestLocale::Facet* self) {
    TimeFieldsDeleteFacet_nid_no_patch(self);
}

void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    Store(self, GuestLocale::Facet{&g_timePutWideVtable.facet, static_cast<std::uint32_t>(refs), 0}, __func__, "facet");
}

void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2Em_nid_postfix(GuestLocale::Facet* self, std::size_t refs) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    Store(self, GuestLocale::Facet{&g_timePutWideVtable.facet, static_cast<std::uint32_t>(refs), 0}, __func__, "facet");
}

void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC1ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (self == nullptr || info == nullptr) GuestFault_nid_no_patch(__func__);
    Store(self, GuestLocale::Facet{&g_timePutWideVtable.facet, static_cast<std::uint32_t>(refs), static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32)}, __func__, "facet");
}

void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEEC2ERKSt8_Locinfom_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage* info, std::size_t refs) {
    if (self == nullptr || info == nullptr) GuestFault_nid_no_patch(__func__);
    Store(self, GuestLocale::Facet{&g_timePutWideVtable.facet, static_cast<std::uint32_t>(refs), static_cast<std::uint32_t>(static_cast<std::uint64_t>(refs) >> 32)}, __func__, "facet");
}

void APS5_VABI _ZNSt8time_putIwSt19ostreambuf_iteratorIwSt11char_traitsIwEEE5_InitERKSt8_Locinfo_nid_postfix(GuestLocale::Facet* self, const GuestLocale::LocinfoStorage*) {
    if (self == nullptr) GuestFault_nid_no_patch(__func__);
    Store(reinterpret_cast<std::byte*>(self) + offsetof(GuestLocale::Facet, vtable), &g_timePutWideVtable.facet, __func__, "facet");
}

std::int32_t APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetintERS3_S5_iiRiRKSt5ctypeIcE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, int lo, int hi, int* val, const GuestLocale::Facet* ctype) {
    return GetIntImpl<char>(self, first, last, lo, hi, val, ctype, __func__);
}

std::int32_t APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetintERS3_S5_iiRiRKSt5ctypeIwE_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, int lo, int hi, int* val, const GuestLocale::Facet* ctype) {
    return GetIntImpl<std::uint16_t>(self, first, last, lo, hi, val, ctype, __func__);
}

bool APS5_VABI _ZNKSt19istreambuf_iteratorIcSt11char_traitsIcEE5equalERKS2__nid_postfix(GuestLocale::InputIterator* self, GuestLocale::InputIterator* right) {
    if (self == nullptr || right == nullptr) throw std::invalid_argument(std::string(__func__) + ": null iterator");
    return CompareIterators<char>(self, right, __func__);
}

bool APS5_VABI _ZNKSt19istreambuf_iteratorIwSt11char_traitsIwEE5equalERKS2__nid_postfix(GuestLocale::InputIterator* self, GuestLocale::InputIterator* right) {
    if (self == nullptr || right == nullptr) throw std::invalid_argument(std::string(__func__) + ": null iterator");
    return CompareIterators<std::uint16_t>(self, right, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE11do_get_timeES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time) {
    return DoGetTimeImpl<char>(self, first, last, stream, state, time, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE11do_get_dateES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time) {
    return DoGetDateImpl<char>(self, first, last, stream, state, time, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE14do_get_weekdayES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase*, std::int32_t* state, GuestTm* time) {
    return DoGetNameFieldImpl<char>(self, first, last, state, time, &GuestTm::tm_wday, kCharDays, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE11do_get_yearES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time) {
    return DoGetYearImpl<char>(self, first, last, stream, state, time, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE16do_get_monthnameES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase*, std::int32_t* state, GuestTm* time) {
    return DoGetNameFieldImpl<char>(self, first, last, state, time, &GuestTm::tm_mon, kCharMonths, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmcc_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, char specifier, char) {
    return DoGetImpl<char>(self, first, last, stream, state, time, specifier, kCharAmPm, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIcSt19istreambuf_iteratorIcSt11char_traitsIcEEE7_GetfmtES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmPKc_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, const char* fmtfirst) {
    return DoGetFmtImpl<char>(self, first, last, stream, state, time, fmtfirst, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE11do_get_timeES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time) {
    return DoGetTimeImpl<std::uint16_t>(self, first, last, stream, state, time, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE11do_get_dateES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time) {
    return DoGetDateImpl<std::uint16_t>(self, first, last, stream, state, time, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE14do_get_weekdayES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase*, std::int32_t* state, GuestTm* time) {
    return DoGetNameFieldImpl<std::uint16_t>(self, first, last, state, time, &GuestTm::tm_wday, WideFieldTable(self, &GuestTimeGetWideFacet::days, kWideDays), __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE11do_get_yearES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time) {
    return DoGetYearImpl<std::uint16_t>(self, first, last, stream, state, time, __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE16do_get_monthnameES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tm_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase*, std::int32_t* state, GuestTm* time) {
    return DoGetNameFieldImpl<std::uint16_t>(self, first, last, state, time, &GuestTm::tm_mon, WideFieldTable(self, &GuestTimeGetWideFacet::months, kWideMonths), __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE3getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmPKwSE__nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, const std::uint16_t* fmtfirst, const std::uint16_t* fmtlast) {
    RequireArgument(self != nullptr && state != nullptr && time != nullptr && (fmtfirst == nullptr) == (fmtlast == nullptr) && fmtlast >= fmtfirst, __func__);
    GuestLocale::GlobalLocaleHold hold;
    const GuestLocale::Facet* ctype = CtypeTraits<std::uint16_t>::FromStream(stream, hold);
    const auto* vtable = LoadTimeGetVtable(self, __func__);
    const auto count = static_cast<std::size_t>(fmtlast - fmtfirst);
    GuestFormat<std::uint16_t> format(fmtfirst, count, __func__, "format");
    std::int32_t current = 0;
    Store(state, current, __func__, "state");
    const auto fail = [&](std::int32_t value) { Store(state, current = value, __func__, "state"); };

    for (std::size_t index = 0; index != count; ++index) {
        if (current != 0) {
            break;
        }
        if (Equal<std::uint16_t>(first, last)) {
            fail(IosEofBit | IosFailBit);
            break;
        }
        const std::uint16_t character = format[index];
        if (CtypeTraits<std::uint16_t>::Narrow(ctype, character, '\0') != '%') {
            if (CtypeTraits<std::uint16_t>::Is(ctype, CtypeSpaceMask, character)) {
                while (!Equal<std::uint16_t>(first, last) &&
                       CtypeTraits<std::uint16_t>::Is(ctype, CtypeSpaceMask, Peek<std::uint16_t>(first))) {
                    Inc<std::uint16_t>(first);
                }
            } else if (CtypeTraits<std::uint16_t>::ToLower(ctype, Peek<std::uint16_t>(first)) !=
                       CtypeTraits<std::uint16_t>::ToLower(ctype, character)) {
                fail(current | IosFailBit);
                break;
            } else {
                Inc<std::uint16_t>(first);
            }
        } else if (++index == count) {
            fail(IosFailBit);
            break;
        } else {
            char specifier = CtypeTraits<std::uint16_t>::Narrow(ctype, format[index], '\0');
            char modifier = '\0';
            if (specifier == 'E' || specifier == 'O' || specifier == 'Q' || specifier == '#') {
                if (++index == count) {
                    fail(IosFailBit);
                    break;
                }
                modifier = specifier;
                specifier = CtypeTraits<std::uint16_t>::Narrow(ctype, format[index], '\0');
            }
            first = LoadTimeGetSlot(vtable, &GuestLocale::TimeGetVtable::get, __func__)(self, first, last, stream, state, time, specifier, modifier);
            current = Load<std::int32_t>(state, __func__, "state");
        }
    }
    return first;
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE6do_getES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmcc_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, char specifier, char) {
    return DoGetImpl<std::uint16_t>(self, first, last, stream, state, time, specifier, WideFieldTable(self, &GuestTimeGetWideFacet::amPm, kWideAmPm), __func__);
}

GuestLocale::InputIterator APS5_VABI _ZNKSt8time_getIwSt19istreambuf_iteratorIwSt11char_traitsIwEEE7_GetfmtES3_S3_RSt8ios_baseRNSt5_IosbIiE8_IostateEP2tmPKc_nid_postfix(const GuestLocale::Facet* self, GuestLocale::InputIterator first, GuestLocale::InputIterator last, GuestLocale::IosBase* stream, std::int32_t* state, GuestTm* time, const char* fmtfirst) {
    return DoGetFmtImpl<std::uint16_t>(self, first, last, stream, state, time, fmtfirst, __func__);
}

int APS5_VABI _ZSt10_GetloctxtIcSt19istreambuf_iteratorIcSt11char_traitsIcEEEiRT0_S5_mPKT__nid_postfix(GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, std::size_t numFields, const char* ptr) {
    return GetGuestLocaleText<char, char>(first, last, numFields, ptr, __func__);
}

int APS5_VABI _ZSt10_GetloctxtIcSt19istreambuf_iteratorIwSt11char_traitsIwEEEiRT0_S5_mPKT__nid_postfix(GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, std::size_t numFields, const char* ptr) {
    return GetGuestLocaleText<char, std::uint16_t>(first, last, numFields, ptr, __func__);
}

int APS5_VABI _ZSt10_GetloctxtIwSt19istreambuf_iteratorIwSt11char_traitsIwEEEiRT0_S5_mPKT__nid_postfix(GuestLocale::InputIterator* first, GuestLocale::InputIterator* last, std::size_t numFields, const std::uint16_t* ptr) {
    return GetGuestLocaleText<std::uint16_t, std::uint16_t>(first, last, numFields, ptr, __func__);
}

}
